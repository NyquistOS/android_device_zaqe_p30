/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include <android-base/thread_annotations.h>

#include "DacPath.h"
#include "DeferredVolume.h"
#include "PcmConverter.h"
#include "core-impl/Stream.h"
#include "core-impl/StreamAlsaBase.h"

namespace aidl::android::hardware::audio::core::p30 {

// An output stream of the primary module.
//
// Routed to the jack, it writes into the deep-buffer PCM with blocking
// writes, and the position it reports comes from the hardware pointer, so
// the framework is paced by the DAC clock. The PCM is always stereo (one
// channel per DAC) and plays 16-bit streams as S16_LE, everything else as
// S32_LE: see PcmConverter. One PCM frame is one frame of the stream.
//
// Routed to the stub device (the jack is empty) or while another stream
// holds the DAC, it has no PCM and consumes data in real time.
//
// The front end has no pause trigger: pausing and draining release the DAC
// (muted, then stopped), resuming claims it again. See DacPath for the
// sequence that keeps every start and stop silent.
//
// The hardware volume (bit-perfect playback) goes to the DACs' attenuators
// when the first frame written after it reaches them, not before: the
// frames still queued in the PCM were produced for the previous volume. See
// VolumeSchedule.
class StreamOutP30 final : public StreamOut, public StreamAlsaBase {
  public:
    friend class ndk::SharedRefBase;
    StreamOutP30(StreamContext&& context,
                 const ::aidl::android::hardware::audio::common::SourceMetadata& sourceMetadata,
                 const std::optional<::aidl::android::media::audio::common::AudioOffloadInfo>&
                         offloadInfo,
                 std::shared_ptr<DacPath> dacPath);
    ~StreamOutP30();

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

    // Methods of 'StreamCommonImpl' and 'IStreamOut', called on Binder threads.
    ndk::ScopedAStatus setConnectedDevices(const ConnectedDevices& devices) override;
    ndk::ScopedAStatus getHwVolume(std::vector<float>* _aidl_return) override;
    ndk::ScopedAStatus setHwVolume(const std::vector<float>& in_channelVolumes) override;

  protected:
    std::vector<alsa::DeviceProfile> getDeviceProfiles() override;

  private:
    void onClose(StreamDescriptor::State) override { defaultOnClose(); }

    bool openPcmLocked(bool preempt) REQUIRES(mLock);
    void closePcmLocked() REQUIRES(mLock);
    bool hasPcmLocked() const REQUIRES(mLock) { return !mAlsaDeviceProxies.empty(); }
    // False if the PCM does not take the data.
    bool writeLocked(void* buffer, size_t frameCount) REQUIRES(mLock);
    // Tells mDeferredVolume where the PCM stands.
    void updatePositionLocked() REQUIRES(mLock);
    StereoVolume hwVolumeLocked() const REQUIRES(mLock);
    void pace(size_t frameCount);

    const std::shared_ptr<DacPath> mDacPath;
    // Unset if the stream's format cannot be played; init() then fails.
    const std::optional<PcmConverter> mConverter;
    // What the PCM is opened with: the stream's rate, two channels and the
    // converter's word.
    struct pcm_config mPcmConfig = {};
    // Converted frames on their way to the PCM, sized for a whole buffer of
    // the stream once and for all. Worker thread only.
    std::vector<int32_t> mPcmBuffer;
    size_t mPcmBufferFrames = 0;
    // Takes the hardware volume to the DAC on time. Called with mLock held;
    // it calls DacPath, never back into the stream.
    DeferredVolume mDeferredVolume;

    // Guards the PCM (mAlsaDeviceProxies of the base class) against
    // setConnectedDevices, which closes it from a Binder thread.
    std::mutex mLock;
    bool mJackRouted GUARDED_BY(mLock) = false;
    bool mUnmuted GUARDED_BY(mLock) = false;
    uint64_t mFramesSinceOpen GUARDED_BY(mLock) = 0;
    std::vector<float> mHwVolumes GUARDED_BY(mLock);
    // CLOCK_MONOTONIC time before which transfer() does not try to open
    // the PCM again, after it failed.
    int64_t mReopenAfterNs GUARDED_BY(mLock) = 0;

    // Real-time consumption without a PCM; worker thread only.
    bool mPacing = false;
    int64_t mPacingStartNs = 0;
    uint64_t mPacedFrames = 0;
};

}  // namespace aidl::android::hardware::audio::core::p30
