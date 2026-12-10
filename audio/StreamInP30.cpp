/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_StreamIn"

#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>

#include <android-base/logging.h>

#include "CaptureSource.h"
#include "StreamInP30.h"

using aidl::android::hardware::audio::common::SinkMetadata;
using aidl::android::media::audio::common::AudioDevice;
using aidl::android::media::audio::common::AudioDeviceDescription;
using aidl::android::media::audio::common::AudioDeviceType;
using aidl::android::media::audio::common::MicrophoneInfo;

namespace aidl::android::hardware::audio::core::p30 {

namespace {

// A read that hits an overrun is retried once the PCM has been prepared
// again.
constexpr int kReadRetries = 2;

// After the front end failed to open, prepare or give data, how long the
// stream records silence before it tries again.
constexpr int64_t kReopenDelayNs = 1'000'000'000;

// What "Mic Select" takes for the stream's devices.
MicRoute routeOf(const std::vector<AudioDevice>& devices) {
    for (const AudioDevice& device : devices) {
        if (device.type.type == AudioDeviceType::IN_MICROPHONE &&
            device.type.connection.empty()) {
            return MicRoute::kBuiltIn;
        }
        if (device.type.type == AudioDeviceType::IN_HEADSET &&
            device.type.connection == AudioDeviceDescription::CONNECTION_ANALOG) {
            return MicRoute::kHeadset;
        }
    }
    return MicRoute::kAutomatic;
}

bool isUnprocessed(const SinkMetadata& metadata) {
    return isUnprocessedSource(captureSourceOf(metadata));
}

}  // namespace

bool StreamInP30::isSupported(int sampleRate, const std::optional<struct pcm_config>& config) {
    // The uplink's rates; the VUL memif in mono mode; S16_LE, or S32_LE with
    // the ADC's 24 bits at the top.
    return config.has_value() &&
           (sampleRate == 8000 || sampleRate == 16000 || sampleRate == 32000 ||
            sampleRate == 48000) &&
           config->channels == 1 &&
           (config->format == PCM_FORMAT_S16_LE || config->format == PCM_FORMAT_S32_LE);
}

StreamInP30::StreamInP30(StreamContext&& context, const SinkMetadata& sinkMetadata,
                         const std::vector<MicrophoneInfo>& microphones,
                         std::shared_ptr<CapturePath> capturePath)
    : StreamIn(std::move(context), microphones),
      StreamAlsaBase(&mContextInstance, sinkMetadata, kReadRetries),
      mCapturePath(std::move(capturePath)),
      mUnprocessed(isUnprocessed(sinkMetadata)),
      mPacer(mSampleRate, mBufferSizeFrames) {
    if (mConfig.has_value()) mPcmConfig = *mConfig;
}

StreamInP30::~StreamInP30() {
    cleanupWorker();
}

::android::status_t StreamInP30::init(DriverCallbackInterface* callback) {
    if (auto status = StreamAlsaBase::init(callback); status != ::android::OK) return status;
    if (!isSupported(mSampleRate, mConfig)) {
        LOG(ERROR) << __func__ << ": cannot record " << mConfig->channels
                   << " channels in tinyalsa format " << mConfig->format << " at " << mSampleRate
                   << " Hz";
        return ::android::NO_INIT;
    }
    return ::android::OK;
}

std::vector<alsa::DeviceProfile> StreamInP30::getDeviceProfiles() {
    return {{.card = mCapturePath->pcmCard(),
             .device = mCapturePath->pcmDevice(),
             .direction = PCM_IN,
             .isExternal = false}};
}

bool StreamInP30::openPcmLocked(bool preempt) {
    if (!mCapturePath->claim(this, preempt, mRoute, mUnprocessed, mSampleRate)) {
        // Another stream records, or the driver refused the set-up: try
        // again a little later, without taking the uplink from anyone.
        mYielded = true;
        mReopenAfterNs = monotonicNowNs() + kReopenDelayNs;
        return false;
    }
    mYielded = false;
    alsa::DeviceProxy proxy = alsa::openProxyForAttachedDevice(getDeviceProfiles().front(),
                                                                &mPcmConfig, mBufferSizeFrames);
    if (proxy.get() == nullptr) {
        LOG(ERROR) << __func__ << ": cannot open the capture front end";
        mCapturePath->release(this);
        mReopenAfterNs = monotonicNowNs() + kReopenDelayNs;
        return false;
    }
    // Started here rather than by the first read: the kernel refuses
    // (-EBUSY) a rate other than the one the uplink runs at, and the stream
    // should know now.
    if (pcm_prepare(proxy.get()->pcm) != 0 || pcm_start(proxy.get()->pcm) != 0) {
        LOG(ERROR) << __func__ << ": cannot start the capture front end at " << mSampleRate
                   << " Hz: " << pcm_get_error(proxy.get()->pcm);
        mCapturePath->release(this, [&proxy] { proxy = alsa::DeviceProxy(); });
        mReopenAfterNs = monotonicNowNs() + kReopenDelayNs;
        return false;
    }
    mAlsaDeviceProxies.push_back(std::move(proxy));
    return true;
}

void StreamInP30::closePcmLocked() {
    // Closed before the ADC powers down, and before another stream can
    // take the uplink.
    mCapturePath->release(this, [this] { mAlsaDeviceProxies.clear(); });
}

::android::status_t StreamInP30::start() {
    // Starting takes the uplink from any other input stream: the audio
    // policy manager starts the input it wants to hear.
    mPacer.reset();
    std::lock_guard guard(mLock);
    mYielded = false;
    mStopped = false;
    if (mRouted && !hasPcmLocked() && !openPcmLocked(true /*preempt*/)) {
        LOG(ERROR) << __func__ << ": no uplink, the stream records silence";
    }
    return ::android::OK;
}

::android::status_t StreamInP30::transfer(void* buffer, size_t frameCount,
                                          size_t* actualFrameCount, int32_t* latencyMs) {
    const size_t bytes = frameCount * mFrameSizeBytes;
    {
        std::lock_guard guard(mLock);
        if (hasPcmLocked() && mCapturePath->shouldYield(this)) {
            LOG(INFO) << __func__ << ": yielding the uplink to another stream";
            closePcmLocked();
            mYielded = true;
        }
        // Paused and resumed, or the PCM failed a while ago: take the
        // uplink again, from another stream only if this one did not give
        // it away.
        if (!hasPcmLocked() && mRouted && !mStopped && monotonicNowNs() >= mReopenAfterNs) {
            openPcmLocked(!mYielded /*preempt*/);
        }
        if (hasPcmLocked()) {
            alsa_device_proxy* proxy = mAlsaDeviceProxies.front().get();
            if (int ret = proxy_read_with_retries(proxy, buffer, bytes, mReadWriteRetries);
                ret != 0) {
                LOG(ERROR) << __func__ << ": read failed: " << ret << ": "
                           << pcm_get_error(proxy->pcm);
                closePcmLocked();
                mReopenAfterNs = monotonicNowNs() + kReopenDelayNs;
            } else {
                mPacer.reset();
                // Muted, the data is replaced, not attenuated: nothing of
                // the microphone reaches the framework.
                if (mCapturePath->isMicMuted()) memset(buffer, 0, bytes);
                *actualFrameCount = frameCount;
                *latencyMs = static_cast<int32_t>(std::min<unsigned>(
                        proxy_get_latency(proxy), std::numeric_limits<int32_t>::max()));
                return ::android::OK;
            }
        }
    }
    memset(buffer, 0, bytes);
    mPacer.pace(frameCount);
    *actualFrameCount = frameCount;
    *latencyMs = getContext().getNominalLatencyMs();
    return ::android::OK;
}

::android::status_t StreamInP30::refinePosition(StreamDescriptor::Position* position) {
    std::lock_guard guard(mLock);
    if (hasPcmLocked()) return StreamAlsaBase::refinePosition(position);
    // Without a PCM, frames are produced in real time: what was read was
    // captured just now.
    return ::android::OK;
}

::android::status_t StreamInP30::drain(StreamDescriptor::DrainMode) {
    // The frames still in the PCM are dropped: the stream stops capturing.
    // The worker reads once more (silence), then goes to standby without
    // calling standby().
    mPacer.reset();
    std::lock_guard guard(mLock);
    mStopped = true;
    if (hasPcmLocked()) closePcmLocked();
    return ::android::OK;
}

::android::status_t StreamInP30::pause() {
    // The front end has no pause trigger: stop it, and let other streams
    // have the uplink. Resuming takes it back.
    mPacer.reset();
    std::lock_guard guard(mLock);
    if (hasPcmLocked()) closePcmLocked();
    mYielded = false;
    return ::android::OK;
}

::android::status_t StreamInP30::flush() {
    mPacer.reset();
    std::lock_guard guard(mLock);
    mStopped = true;
    if (hasPcmLocked()) closePcmLocked();
    return ::android::OK;
}

::android::status_t StreamInP30::standby() {
    mPacer.reset();
    std::lock_guard guard(mLock);
    mStopped = true;
    if (hasPcmLocked()) closePcmLocked();
    return ::android::OK;
}

void StreamInP30::shutdown() {
    mPacer.reset();
    std::lock_guard guard(mLock);
    mStopped = true;
    if (hasPcmLocked()) closePcmLocked();
}

ndk::ScopedAStatus StreamInP30::setConnectedDevices(const ConnectedDevices& devices) {
    if (auto status = StreamCommonImpl::setConnectedDevices(devices); !status.isOk()) {
        return status;
    }
    std::lock_guard guard(mLock);
    const bool routed = !devices.empty();
    if (routed && !mRouted) mReopenAfterNs = 0;
    mRouted = routed;
    mRoute = routeOf(devices);
    // Unrouted (the patch is going away): let go of the uplink at once.
    if (!routed && hasPcmLocked()) {
        closePcmLocked();
    } else {
        mCapturePath->setRoute(this, mRoute);
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus StreamInP30::updateMetadata(const SinkMetadata& in_sinkMetadata) {
    if (auto status = StreamIn::updateMetadata(in_sinkMetadata); !status.isOk()) return status;
    std::lock_guard guard(mLock);
    mUnprocessed = isUnprocessed(in_sinkMetadata);
    mCapturePath->setUnprocessed(this, mUnprocessed);
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::audio::core::p30
