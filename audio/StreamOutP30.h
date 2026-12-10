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
#include "core-impl/Stream.h"
#include "core-impl/StreamAlsaBase.h"

namespace aidl::android::hardware::audio::core::p30 {

// An output stream of the primary module.
//
// Routed to the jack, it writes into the deep-buffer PCM with blocking
// writes, and the position it reports comes from the hardware pointer, so
// the framework is paced by the DAC clock. Routed to the stub device (the
// jack is empty) or while another stream holds the DAC, it has no PCM and
// consumes data in real time.
//
// The front end has no pause trigger: pausing and draining release the DAC
// (muted, then stopped), resuming claims it again. See DacPath for the
// power sequence that keeps every start and stop silent.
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
    void pace(size_t frameCount);

    const std::shared_ptr<DacPath> mDacPath;

    // Guards the PCM (mAlsaDeviceProxies of the base class) against
    // setConnectedDevices, which closes it from a Binder thread.
    std::mutex mLock;
    bool mJackRouted GUARDED_BY(mLock) = false;
    bool mUnmuted GUARDED_BY(mLock) = false;
    uint64_t mFramesSinceOpen GUARDED_BY(mLock) = 0;
    std::vector<float> mHwVolumes GUARDED_BY(mLock);

    // Real-time consumption without a PCM; worker thread only.
    bool mPacing = false;
    int64_t mPacingStartNs = 0;
    uint64_t mPacedFrames = 0;
};

}  // namespace aidl::android::hardware::audio::core::p30
