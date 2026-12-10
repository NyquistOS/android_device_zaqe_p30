/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <memory>
#include <mutex>
#include <vector>

#include <android-base/thread_annotations.h>

#include "CapturePath.h"
#include "RealTimePacer.h"
#include "core-impl/Stream.h"
#include "core-impl/StreamAlsaBase.h"

namespace aidl::android::hardware::audio::core::p30 {

// An input stream of the primary module: the uplink, from the built-in or
// the headset microphone, in mono (only the left ADC has a microphone) at
// 8, 16, 32 or 48 kHz, 16-bit or 32-bit with 24 significant bits.
//
// Started, it claims the uplink from any other input stream (CapturePath)
// and reads the capture PCM with blocking reads, so the framework is paced
// by the ADC clock and the position comes from the hardware pointer. It
// routes the uplink to its device and processes it for the source of its
// clients.
//
// Without the PCM (another stream took the uplink, or the PCM failed) it
// produces silence in real time, and tries again to take the uplink. With
// the microphones muted (IModule::setMicMute) it reads silence.
class StreamInP30 final : public StreamIn, public StreamAlsaBase {
  public:
    friend class ndk::SharedRefBase;
    StreamInP30(StreamContext&& context,
                const ::aidl::android::hardware::audio::common::SinkMetadata& sinkMetadata,
                const std::vector<::aidl::android::media::audio::common::MicrophoneInfo>&
                        microphones,
                std::shared_ptr<CapturePath> capturePath);
    ~StreamInP30();

    // Whether the module records streams of this configuration.
    static bool isSupported(int sampleRate, const std::optional<struct pcm_config>& config);

    // Methods of 'DriverInterface', called on the worker thread.
    ::android::status_t init(DriverCallbackInterface* callback) override;
    ::android::status_t drain(StreamDescriptor::DrainMode mode) override;
    ::android::status_t flush() override;
    ::android::status_t pause() override;
    ::android::status_t standby() override;
    ::android::status_t start() override;
    ::android::status_t transfer(void* buffer, size_t frameCount, size_t* actualFrameCount,
                                 int32_t* latencyMs) override;
    ::android::status_t refinePosition(StreamDescriptor::Position* position) override;
    void shutdown() override;

    // Methods of 'StreamCommonImpl' and 'IStreamIn', called on Binder threads.
    ndk::ScopedAStatus setConnectedDevices(const ConnectedDevices& devices) override;
    ndk::ScopedAStatus updateMetadata(
            const ::aidl::android::hardware::audio::common::SinkMetadata& in_sinkMetadata)
            override;

  protected:
    std::vector<alsa::DeviceProfile> getDeviceProfiles() override;

  private:
    void onClose(StreamDescriptor::State) override { defaultOnClose(); }

    bool openPcmLocked(bool preempt) REQUIRES(mLock);
    void closePcmLocked() REQUIRES(mLock);
    bool hasPcmLocked() const REQUIRES(mLock) { return !mAlsaDeviceProxies.empty(); }

    const std::shared_ptr<CapturePath> mCapturePath;
    struct pcm_config mPcmConfig = {};

    // Guards the PCM (mAlsaDeviceProxies of the base class) against
    // setConnectedDevices, which closes it from a Binder thread.
    std::mutex mLock;
    MicRoute mRoute GUARDED_BY(mLock) = MicRoute::kAutomatic;
    bool mRouted GUARDED_BY(mLock) = false;
    bool mUnprocessed GUARDED_BY(mLock) = false;
    // Whether the stream gave the uplink to another one: it takes it back
    // only once it is free, or when it is started again.
    bool mYielded GUARDED_BY(mLock) = false;
    // Whether the stream stopped capturing (standby, drain, flush): it
    // opens the PCM again only when started. A paused stream resumes at
    // its next read.
    bool mStopped GUARDED_BY(mLock) = true;
    // CLOCK_MONOTONIC time before which transfer() does not try to open
    // the PCM again, after it failed.
    int64_t mReopenAfterNs GUARDED_BY(mLock) = 0;

    // Real-time silence without a PCM; worker thread only.
    RealTimePacer mPacer;
};

}  // namespace aidl::android::hardware::audio::core::p30
