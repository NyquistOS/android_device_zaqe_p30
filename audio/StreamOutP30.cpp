/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_StreamOut"

#include <sound/asound.h>
#include <sys/ioctl.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <limits>
#include <optional>
#include <utility>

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

// After the front end failed to open, prepare or take data, how long the
// stream plays into nothing before it tries again on its own (start()
// tries at once). Every try muxes the I2S1 pins and takes the DAC.
constexpr int64_t kReopenDelayNs = 1'000'000'000;

int64_t nowNs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return audio_utils_ns_from_timespec(&ts);
}

bool isJack(const AudioDevice& device) {
    // Headphones, headsets and line inputs plugged into the 3.5 mm jack.
    return device.type.connection == AudioDeviceDescription::CONNECTION_ANALOG;
}

// The stream's format, as the reference implementation translates it into a
// tinyalsa format (alsa::getPcmConfig), and its channel count.
std::optional<PcmConverter> makeConverter(const std::optional<struct pcm_config>& config) {
    if (!config.has_value()) return std::nullopt;
    SampleFormat format;
    switch (config->format) {
        case PCM_FORMAT_S16_LE:
            format = SampleFormat::kInt16;
            break;
        case PCM_FORMAT_S32_LE:
            format = SampleFormat::kInt32;
            break;
        case PCM_FORMAT_FLOAT_LE:
            format = SampleFormat::kFloat;
            break;
        case PCM_FORMAT_S24_LE:  // AUDIO_FORMAT_PCM_8_24_BIT
            format = SampleFormat::kQ8_23;
            break;
        case PCM_FORMAT_S24_3LE:  // AUDIO_FORMAT_PCM_24_BIT_PACKED
            format = SampleFormat::kPacked24;
            break;
        default:
            return std::nullopt;
    }
    if (!PcmConverter::isSupported(format, config->channels)) return std::nullopt;
    return PcmConverter(format, config->channels);
}

}  // namespace

StreamOutP30::StreamOutP30(StreamContext&& context, const SourceMetadata& sourceMetadata,
                           const std::optional<AudioOffloadInfo>& offloadInfo,
                           std::shared_ptr<DacPath> dacPath)
    : StreamOut(std::move(context), offloadInfo),
      StreamAlsaBase(&mContextInstance, sourceMetadata, kWriteRetries),
      mDacPath(std::move(dacPath)),
      mConverter(makeConverter(mConfig)),
      mDeferredVolume(mSampleRate,
                      [this](const StereoVolume& volume) {
                          mDacPath->setVolume(this, volume.left, volume.right);
                      }),
      mHwVolumes(mConfig.has_value() ? mConfig->channels : 2, 1.0f) {
    if (!mConverter.has_value()) return;
    mPcmConfig.channels = 2;
    mPcmConfig.rate = mSampleRate;
    mPcmConfig.format = mConverter->pcmWord() == PcmWord::kS16 ? PCM_FORMAT_S16_LE
                                                                : PCM_FORMAT_S32_LE;
    if (!mConverter->isPassthrough()) {
        mPcmBufferFrames = std::max<size_t>(mBufferSizeFrames, 1);
        mPcmBuffer.resize(mPcmBufferFrames * mConverter->pcmFrameSize() / sizeof(int32_t));
    }
}

StreamOutP30::~StreamOutP30() {
    cleanupWorker();
}

::android::status_t StreamOutP30::init(DriverCallbackInterface* callback) {
    if (auto status = StreamAlsaBase::init(callback); status != ::android::OK) return status;
    if (!mConverter.has_value()) {
        LOG(ERROR) << __func__ << ": cannot play " << mConfig->channels
                   << " channels in tinyalsa format " << mConfig->format;
        return ::android::NO_INIT;
    }
    return ::android::OK;
}

std::vector<alsa::DeviceProfile> StreamOutP30::getDeviceProfiles() {
    return {mDacPath->getDeviceProfile()};
}

StereoVolume StreamOutP30::hwVolumeLocked() const {
    // A mono stream has one volume, for both DACs.
    if (mHwVolumes.empty()) return {};
    return {.left = mHwVolumes.front(), .right = mHwVolumes.back()};
}

bool StreamOutP30::openPcmLocked(bool preempt) {
    // Nothing is queued in a new PCM: the latest volume applies from the
    // start.
    const StereoVolume volume = hwVolumeLocked();
    if (!mDacPath->claim(this, preempt, mSampleRate, volume.left, volume.right)) return false;
    alsa::DeviceProxy proxy = alsa::openProxyForAttachedDevice(mDacPath->getDeviceProfile(),
                                                                &mPcmConfig, mBufferSizeFrames);
    if (proxy.get() == nullptr) {
        LOG(ERROR) << __func__ << ": cannot open the DAC front end";
        mDacPath->release(this);
        mReopenAfterNs = nowNs() + kReopenDelayNs;
        return false;
    }
    // Prepared here rather than by the first write, which would only fail
    // and leave the stream writing into a PCM that never runs. The front
    // end takes the audio PLL here: the kernel refuses (-EBUSY) a rate of
    // the other family (44.1 kHz or 48 kHz multiples) while another stream
    // holds the PLL.
    if (pcm_prepare(proxy.get()->pcm) != 0) {
        LOG(ERROR) << __func__ << ": cannot prepare the DAC front end at " << mSampleRate
                   << " Hz: " << pcm_get_error(proxy.get()->pcm);
        mDacPath->release(this, [&proxy] { proxy = alsa::DeviceProxy(); });
        mReopenAfterNs = nowNs() + kReopenDelayNs;
        return false;
    }
    mAlsaDeviceProxies.push_back(std::move(proxy));
    mUnmuted = false;
    mFramesSinceOpen = 0;
    return true;
}

void StreamOutP30::closePcmLocked() {
    // The frames still queued are dropped (or have been played out by
    // drain()), and with them the volume changes waiting for them: the next
    // PCM starts with the latest volume.
    mDeferredVolume.reset();
    // Muted, and the I2S1 pins released, while the PCM still runs; then
    // closed, before the DAC goes to another stream.
    mDacPath->release(this, [this] { mAlsaDeviceProxies.clear(); });
    mUnmuted = false;
    mFramesSinceOpen = 0;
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
        if (!hasPcmLocked() && mJackRouted && nowNs() >= mReopenAfterNs) {
            openPcmLocked(false /*preempt*/);
        }
        if (hasPcmLocked() && !writeLocked(buffer, frameCount)) {
            // The front end does not take data: play into nothing rather
            // than spin on a PCM that does not run.
            closePcmLocked();
            mReopenAfterNs = nowNs() + kReopenDelayNs;
        } else if (hasPcmLocked()) {
            mPacing = false;
            alsa_device_proxy* proxy = mAlsaDeviceProxies.front().get();
            if (!mUnmuted && proxy->pcm != nullptr &&
                mFramesSinceOpen >= pcm_get_buffer_size(proxy->pcm) / 2) {
                // Past the start threshold (tinyalsa's default, half the
                // buffer): the I2S clocks run.
                mDacPath->unmute(this);
                mUnmuted = true;
            }
            updatePositionLocked();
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

bool StreamOutP30::writeLocked(void* buffer, size_t frameCount) {
    alsa_device_proxy* proxy = mAlsaDeviceProxies.front().get();
    const float gain = mGain;
    const size_t pcmFrameSize = mConverter->pcmFrameSize();
    auto* in = static_cast<uint8_t*>(buffer);
    while (frameCount > 0) {
        // Stereo 16 and 32-bit frames are written as they are; the others
        // are converted, a buffer at a time.
        size_t frames = frameCount;
        void* pcmData = in;
        if (!mConverter->isPassthrough()) {
            frames = std::min(frameCount, mPcmBufferFrames);
            mConverter->convert(in, mPcmBuffer.data(), frames);
            pcmData = mPcmBuffer.data();
        }
        const size_t bytes = frames * pcmFrameSize;
        alsa::applyGain(pcmData, gain, bytes, mPcmConfig.format, mPcmConfig.channels);
        if (int ret = proxy_write_with_retries(proxy, pcmData, bytes, mReadWriteRetries);
            ret != 0) {
            // Underruns have been recovered from by now (tinyalsa prepares
            // the PCM again): this one does not go away.
            LOG(ERROR) << __func__ << ": write failed: " << ret << ": "
                       << pcm_get_error(proxy->pcm);
            return false;
        }
        mFramesSinceOpen += frames;
        in += frames * mConverter->streamFrameSize();
        frameCount -= frames;
    }
    return true;
}

void StreamOutP30::updatePositionLocked() {
    // The PCM's status gives its state, the free space in its buffer and
    // the time of its hardware pointer (CLOCK_MONOTONIC, as the proxy opens
    // it) at once. Not running, the time is the current time.
    struct pcm* pcm = mAlsaDeviceProxies.front().get()->pcm;
    struct snd_pcm_status status = {};
    if (pcm == nullptr ||
        ioctl(pcm_get_file_descriptor(pcm), SNDRV_PCM_IOCTL_STATUS, &status) != 0) {
        // Where the PCM stands is unknown: take it as played out, so that
        // volume changes apply now rather than never.
        mDeferredVolume.setPosition(mFramesSinceOpen, {.presented = mFramesSinceOpen});
        return;
    }
    // After an underrun more than the buffer may be free: nothing is queued.
    const snd_pcm_uframes_t bufferFrames = pcm_get_buffer_size(pcm);
    const uint64_t queued = status.avail < bufferFrames ? bufferFrames - status.avail : 0;
    mDeferredVolume.setPosition(
            mFramesSinceOpen,
            {.presented = mFramesSinceOpen > queued ? mFramesSinceOpen - queued : 0,
             .timeNs = audio_utils_ns_from_timespec(&status.tstamp),
             .running = status.state == SNDRV_PCM_STATE_RUNNING ||
                        status.state == SNDRV_PCM_STATE_DRAINING});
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
    // The volume changes still due apply while the queued frames play out.
    updatePositionLocked();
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
                    std::chrono::nanoseconds(mDacPath->muteRampTime(this)).count();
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
    mDeferredVolume.stop();
}

ndk::ScopedAStatus StreamOutP30::setConnectedDevices(const ConnectedDevices& devices) {
    if (auto status = StreamCommonImpl::setConnectedDevices(devices); !status.isOk()) {
        return status;
    }
    const bool jackRouted = std::any_of(devices.begin(), devices.end(), isJack);
    std::lock_guard guard(mLock);
    // Routed anew: the front end may well open now.
    if (jackRouted && !mJackRouted) mReopenAfterNs = 0;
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
    // the data: it goes to the DACs' digital attenuators. It applies to the
    // frames written from now on, so it waits for the frames already in the
    // PCM to play (it switches between hardware volume and software volume
    // at buffer boundaries).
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
    mDeferredVolume.request(hwVolumeLocked(), mFramesSinceOpen);
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::audio::core::p30
