/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <array>
#include <chrono>
#include <condition_variable>
#include <mutex>

#include <android-base/thread_annotations.h>

#include "DacVolume.h"
#include "alsa/UtilsAlsa.h"

struct mixer;
struct mixer_ctl;

namespace aidl::android::hardware::audio::core::p30 {

// The ES9018K2M headphone path: the deep-buffer front end that feeds I2S1,
// the two DACs (one per channel) and the WSP6580Q anti-pop switch.
//
// Every output stream of the primary module plays through the same front
// end, so the DAC has at most one owner. A stream claims it before opening
// the PCM and releases it before closing the PCM; ownership drives the
// power sequence, which keeps the DAC output muted whenever the I2S clocks
// start or stop:
//
//   claim:   DACs muted -> I2S1 pins, DAC power, anti-pop switch closed
//   (the owner opens the PCM and starts writing)
//   unmute:  once the PCM runs, the DACs ramp up from mute
//   release: DACs muted -> anti-pop switch open, DAC power off, I2S1 pins
//   (the owner closes the PCM)
//
// The DACs' attenuators carry the hardware volume of bit-perfect playback.
// A volume of zero mutes its DAC instead, with the same soft mute.
class DacPath {
  public:
    // Opaque identity of a stream; only compared, never dereferenced.
    using Owner = const void*;

    // Time the soft mute of the DACs gets to pull the output down before the
    // anti-pop switch opens and the I2S clocks stop.
    static constexpr std::chrono::milliseconds kMuteSettle{20};

    // Finds the card and the front end, and puts the path in its idle
    // state: powered down, DACs muted at 0 dB.
    DacPath();
    ~DacPath();
    DacPath(const DacPath&) = delete;
    DacPath& operator=(const DacPath&) = delete;

    // ALSA card and PCM device of the front end, found by name so that a
    // reordered dai_link list does not silently break it.
    alsa::DeviceProfile getDeviceProfile();

    // Makes 'owner' the owner of the DAC and powers the path up, muted, with
    // the attenuators at the given per-channel volumes. If another stream
    // owns the DAC and 'preempt' is set, asks it to yield and waits for it
    // to do so; otherwise fails right away. Returns whether 'owner' owns the
    // DAC on return.
    bool claim(Owner owner, bool preempt, float left, float right);
    // Whether another stream has asked the owner to yield. The owner checks
    // this before every write and releases the DAC when it is set.
    bool shouldYield(Owner owner);
    // Unmutes the DACs; called by the owner once its PCM runs.
    void unmute(Owner owner);
    // Mutes the DACs and powers the path down. Called by the owner while its
    // PCM still runs, right before closing it. No-op for non-owners.
    void release(Owner owner);
    // Sets the DAC attenuators if 'owner' owns the DAC (hardware volume of
    // bit-perfect playback): to the nearest 0.5 dB step, down to the
    // attenuators' floor (-127.5 dB). A volume of 0.0 mutes its DAC.
    void setVolume(Owner owner, float left, float right);

  private:
    struct Controls {
        struct mixer_ctl* frontEndHdClock = nullptr;
        struct mixer_ctl* i2s1 = nullptr;
        struct mixer_ctl* mute[2] = {};
        struct mixer_ctl* volume[2] = {};
    };

    void resolveLocked() REQUIRES(mLock);
    void setMutedLocked(bool muted) REQUIRES(mLock);
    void setVolumeLocked(float left, float right) REQUIRES(mLock);
    // Brings the DACs' mutes and attenuators to what mMuted and mChannels
    // ask for.
    void applyLocked() REQUIRES(mLock);
    bool isAudibleLocked() const REQUIRES(mLock);
    void setI2s1Locked(bool on) REQUIRES(mLock);

    // Serialises claimers, so that a stream waiting for the owner to yield
    // cannot be overtaken by another one.
    std::mutex mClaimLock;
    std::mutex mLock ACQUIRED_AFTER(mClaimLock);
    std::condition_variable mOwnerReleased;
    bool mResolved GUARDED_BY(mLock) = false;
    int mCard GUARDED_BY(mLock) = 0;
    int mDevice GUARDED_BY(mLock) = 0;
    struct mixer* mMixer GUARDED_BY(mLock) = nullptr;
    Controls mControls GUARDED_BY(mLock);
    Owner mOwner GUARDED_BY(mLock) = nullptr;
    bool mYieldRequested GUARDED_BY(mLock) = false;
    // Whether the path is muted: from claim() to unmute(), and in release().
    bool mMuted GUARDED_BY(mLock) = true;
    // What each DAC (left, right) is asked to do by the volume.
    std::array<DacChannelSetting, 2> mChannels GUARDED_BY(mLock) = {
            DacChannelSetting{.muted = false, .step = kDacVolumeMaxStep},
            DacChannelSetting{.muted = false, .step = kDacVolumeMaxStep}};
    // The state of the controls: whether each DAC's mute is on, and its
    // attenuator step (-1 when unknown).
    std::array<bool, 2> mDacMuted GUARDED_BY(mLock) = {false, false};
    std::array<int, 2> mDacStep GUARDED_BY(mLock) = {-1, -1};
};

}  // namespace aidl::android::hardware::audio::core::p30
