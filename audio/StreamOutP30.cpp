/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_StreamOut"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <limits>

#include <android-base/logging.h>
#include <audio_utils/clock.h>

#include "StreamOutP30.h"

using aidl::android::hardware::audio::common::SourceMetadata;
using aidl::android::media::audio::common::AudioDevice;
using aidl::android::media::audio::common::AudioDeviceDescription;
using aidl::android::media::audio::common::AudioOffloadInfo;

namespace aidl::android::hardware::audio::core::p30 {

namespace {

// A write that hits an underrun is retried once the PCM has been prepared
// again.
constexpr int kWriteRetries = 2;

int64_t nowNs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return audio_utils_ns_from_timespec(&ts);
}

bool isJack(const AudioDevice& device) {
    // Headphones, headsets and line inputs plugged into the 3.5 mm jack.
    return device.type.connection == AudioDeviceDescription::CONNECTION_ANALOG;
}

}  // namespace

StreamOutP30::StreamOutP30(StreamContext&& context, const SourceMetadata& sourceMetadata,
                           const std::optional<AudioOffloadInfo>& offloadInfo,
                           std::shared_ptr<DacPath> dacPath)
    : StreamOut(std::move(context), offloadInfo),
      StreamAlsaBase(&mContextInstance, sourceMetadata, kWriteRetries),
      mDacPath(std::move(dacPath)),
      mHwVolumes(mConfig.has_value() ? mConfig->channels : 2, 1.0f) {}

StreamOutP30::~StreamOutP30() {
    cleanupWorker();
}

std::vector<alsa::DeviceProfile> StreamOutP30::getDeviceProfiles() {
    return {mDacPath->getDeviceProfile()};
}

bool StreamOutP30::openPcmLocked(bool preempt) {
    const float left = mHwVolumes.empty() ? 1.0f : mHwVolumes.front();
    const float right = mHwVolumes.empty() ? 1.0f : mHwVolumes.back();
    if (!mDacPath->claim(this, preempt, left, right)) return false;
    if (openDeviceProxies(&mAlsaDeviceProxies) != ::android::OK) {
        LOG(ERROR) << __func__ << ": cannot open the DAC front end";
        mAlsaDeviceProxies.clear();
        mDacPath->release(this);
        return false;
    }
    mUnmuted = false;
    mFramesSinceOpen = 0;
    return true;
}

void StreamOutP30::closePcmLocked() {
    // Muted and powered down while the PCM still runs, then closed.
    mDacPath->release(this);
    mAlsaDeviceProxies.clear();
    mUnmuted = false;
}

::android::status_t StreamOutP30::start() {
    // Starting playback takes the DAC from any other stream of the module:
    // the audio policy manager only starts a stream that is meant to be
    // heard, for instance a bit-perfect one after rerouting everything else.
    mPacing = false;
    std::lock_guard guard(mLock);
    if (mJackRouted && !hasPcmLocked() && !openPcmLocked(true /*preempt*/)) {
        LOG(ERROR) << __func__ << ": no DAC, the stream plays into nothing";
    }
    return ::android::OK;
}

::android::status_t StreamOutP30::transfer(void* buffer, size_t frameCount,
                                           size_t* actualFrameCount, int32_t* latencyMs) {
    {
        std::lock_guard guard(mLock);
        if (hasPcmLocked() && mDacPath->shouldYield(this)) {
            LOG(INFO) << __func__ << ": yielding the DAC to another stream";
            closePcmLocked();
        }
        // Back on the jack, or the DAC is free again: take it, without
        // taking it from a stream that holds it.
        if (!hasPcmLocked() && mJackRouted) openPcmLocked(false /*preempt*/);
        if (hasPcmLocked()) {
            mPacing = false;
            const size_t bytes = frameCount * mFrameSizeBytes;
            alsa::applyGain(buffer, mGain, bytes, mConfig->format, mConfig->channels);
            alsa_device_proxy* proxy = mAlsaDeviceProxies.front().get();
            if (int ret = proxy_write_with_retries(proxy, buffer, bytes, mReadWriteRetries);
                ret != 0) {
                LOG(WARNING) << __func__ << ": write failed: " << ret;
            }
            mFramesSinceOpen += frameCount;
            if (!mUnmuted && proxy->pcm != nullptr &&
                mFramesSinceOpen >= pcm_get_buffer_size(proxy->pcm) / 2) {
                // Past the start threshold (tinyalsa's default, half the
                // buffer): the I2S clocks run.
                mDacPath->unmute(this);
                mUnmuted = true;
            }
            *actualFrameCount = frameCount;
            *latencyMs = static_cast<int32_t>(std::min<unsigned>(
                    proxy_get_latency(proxy), std::numeric_limits<int32_t>::max()));
            return ::android::OK;
        }
    }
    pace(frameCount);
    *actualFrameCount = frameCount;
    *latencyMs = getContext().getNominalLatencyMs();
    return ::android::OK;
}

void StreamOutP30::pace(size_t frameCount) {
    const int64_t now = nowNs();
    if (!mPacing) {
        mPacing = true;
        mPacingStartNs = now;
        mPacedFrames = 0;
    }
    mPacedFrames += frameCount;
    // Keep the frame count below one second, so that the arithmetic below
    // cannot overflow however long the stream plays.
    if (const uint64_t seconds = mPacedFrames / mSampleRate; seconds > 0) {
        mPacingStartNs += static_cast<int64_t>(seconds) * NANOS_PER_SECOND;
        mPacedFrames -= seconds * mSampleRate;
    }
    const int64_t due = mPacingStartNs + static_cast<int64_t>(mPacedFrames * NANOS_PER_SECOND /
                                                             static_cast<uint64_t>(mSampleRate));
    if (due > now) {
        const struct timespec ts = {.tv_sec = static_cast<time_t>(due / NANOS_PER_SECOND),
                                    .tv_nsec = static_cast<long>(due % NANOS_PER_SECOND)};
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
    } else if (now - due > static_cast<int64_t>(mBufferSizeFrames) * NANOS_PER_SECOND /
                                   mSampleRate) {
        // The writer stalled for longer than a buffer: start over instead of
        // consuming the backlog at once.
        mPacing = false;
    }
}

::android::status_t StreamOutP30::refinePosition(StreamDescriptor::Position* position) {
    std::lock_guard guard(mLock);
    if (hasPcmLocked()) return StreamAlsaBase::refinePosition(position);
    // Without a PCM, data is consumed in real time: what was consumed has
    // been presented.
    return ::android::OK;
}

::android::status_t StreamOutP30::drain(StreamDescriptor::DrainMode) {
    mPacing = false;
    std::lock_guard guard(mLock);
    if (!hasPcmLocked()) return ::android::OK;
    // Let the queued frames play, minus the tail the DACs fade out while
    // muting, then stop with the clocks still running.
    struct pcm* pcm = mAlsaDeviceProxies.front().get()->pcm;
    if (pcm != nullptr && !mUnmuted && mFramesSinceOpen > 0 && pcm_start(pcm) == 0) {
        // Fewer frames than the start threshold were written: start now.
        mDacPath->unmute(this);
        mUnmuted = true;
    }
    if (pcm != nullptr && mUnmuted) {
        unsigned int avail = 0;
        struct timespec ts;
        if (pcm_get_htimestamp(pcm, &avail, &ts) == 0) {
            const unsigned int bufferFrames = pcm_get_buffer_size(pcm);
            const int64_t queuedNs = static_cast<int64_t>(bufferFrames > avail
                                                                  ? bufferFrames - avail
                                                                  : 0) *
                                     NANOS_PER_SECOND / mSampleRate;
            const int64_t settleNs =
                    std::chrono::nanoseconds(DacPath::kMuteSettle).count();
            if (queuedNs > settleNs) {
                const struct timespec wait = {
                        .tv_sec = static_cast<time_t>((queuedNs - settleNs) / NANOS_PER_SECOND),
                        .tv_nsec = static_cast<long>((queuedNs - settleNs) % NANOS_PER_SECOND)};
                nanosleep(&wait, nullptr);
            }
        }
    }
    closePcmLocked();
    return ::android::OK;
}

::android::status_t StreamOutP30::pause() {
    // The front end has no pause trigger: stop it, muted first. Frames still
    // queued are dropped and counted as played; resuming starts a new run.
    mPacing = false;
    std::lock_guard guard(mLock);
    if (hasPcmLocked()) closePcmLocked();
    return ::android::OK;
}

::android::status_t StreamOutP30::flush() {
    // Only called while paused, when nothing is queued any more.
    mPacing = false;
    std::lock_guard guard(mLock);
    if (hasPcmLocked()) closePcmLocked();
    return ::android::OK;
}

::android::status_t StreamOutP30::standby() {
    mPacing = false;
    std::lock_guard guard(mLock);
    if (hasPcmLocked()) closePcmLocked();
    return ::android::OK;
}

void StreamOutP30::shutdown() {
    mPacing = false;
    std::lock_guard guard(mLock);
    if (hasPcmLocked()) closePcmLocked();
}

ndk::ScopedAStatus StreamOutP30::setConnectedDevices(const ConnectedDevices& devices) {
    if (auto status = StreamCommonImpl::setConnectedDevices(devices); !status.isOk()) {
        return status;
    }
    const bool jackRouted = std::any_of(devices.begin(), devices.end(), isJack);
    std::lock_guard guard(mLock);
    mJackRouted = jackRouted;
    // Unrouted from the jack (unplugged, or rerouted by the policy manager):
    // let go of the DAC right away, other streams may need it.
    if (!jackRouted && hasPcmLocked()) closePcmLocked();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus StreamOutP30::getHwVolume(std::vector<float>* _aidl_return) {
    std::lock_guard guard(mLock);
    *_aidl_return = mHwVolumes;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus StreamOutP30::setHwVolume(const std::vector<float>& in_channelVolumes) {
    // The framework applies the volume of bit-perfect playback here, after
    // the data: it goes to the DACs' digital attenuators.
    std::lock_guard guard(mLock);
    if (in_channelVolumes.size() != mHwVolumes.size()) {
        LOG(ERROR) << __func__ << ": " << in_channelVolumes.size() << " volumes for "
                   << mHwVolumes.size() << " channels";
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    for (float volume : in_channelVolumes) {
        if (!(volume >= static_cast<float>(HW_VOLUME_MIN) &&
              volume <= static_cast<float>(HW_VOLUME_MAX))) {
            LOG(ERROR) << __func__ << ": volume out of range: " << volume;
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
        }
    }
    mHwVolumes = in_channelVolumes;
    mDacPath->setVolume(this, mHwVolumes.front(), mHwVolumes.back());
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::audio::core::p30
