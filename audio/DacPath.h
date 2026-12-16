/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>

#include <android-base/thread_annotations.h>

#include "DacVolume.h"
#include "alsa/UtilsAlsa.h"

struct mixer;
struct mixer_ctl;

namespace aidl::android::hardware::audio::core::p30 {

// The ES9018K2M headphone path: the deep-buffer front end that feeds I2S1,
// and the two DACs (one per channel), a codec on its DAI link.
//
// The kernel powers the DACs and the WSP6580Q output switch behind them
// through DAPM, while a stream runs on the link and the jack holds
// something, and powers them down the DAI link's power-down delay
// (pmdown_time, the user's idle power-down delay, see DacService) after the
// stream stops; ASoC also mutes the DACs while no stream is prepared. What
// is left to the HAL is the I2S1 pin mux, the DACs' attenuators and keeping
// the DACs muted until the I2S clocks run and before they stop.
//
// Every output stream of the primary module plays through the same front
// end, so the DAC has at most one owner. A stream claims it before opening
// the PCM and closes the PCM as it releases it:
//
//   claim:   DACs muted -> I2S1 pins muxed
//   (the owner opens and prepares the PCM and starts writing; DAPM powers
//   the path)
//   unmute:  once the PCM runs, the DACs ramp up from mute
//   release: DACs muted, ramped down -> I2S1 pins released -> the owner's
//            PCM closed -> the DAC free for the next owner
//
// The next owner thus never opens the front end while the previous one
// still holds it, nor while the audio PLL still runs at the previous
// owner's rate family (the kernel refuses a prepare at the other family
// with -EBUSY while a stream holds the PLL).
//
// The DACs' attenuators carry the hardware volume of bit-perfect playback.
// A volume of zero mutes its DAC instead, with the same soft mute.
//
// The user's settings of the DACs (DacService) change through
// reconfigure(), which keeps the DACs soft-muted while they change if a
// stream plays.
class DacPath {
  public:
    // Opaque identity of a stream; only compared, never dereferenced.
    using Owner = const void*;

    // The longest release() waits for the DACs' soft mute to pull the output
    // down before the I2S clocks stop. The mute ramps at the rate the user
    // sets ("DAC Volume Ramp Rate"): a full ramp takes 42.5 ms at 48 kHz at
    // the default rate, 255 ms at 8 kHz, and up to 8.2 s at the slowest
    // rate. Past this bound, the DACs' handling of the lost lock takes over.
    static constexpr std::chrono::milliseconds kMaxMuteRamp{300};

    // Finds the card and the front end, and puts the path in its idle
    // state: I2S1 pins released, DACs muted at 0 dB.
    DacPath();
    ~DacPath();
    DacPath(const DacPath&) = delete;
    DacPath& operator=(const DacPath&) = delete;

    // ALSA card and PCM device of the front end, found by name so that a
    // reordered dai_link list does not silently break it.
    alsa::DeviceProfile getDeviceProfile();

    // Makes 'owner' the owner of the DAC and muxes the I2S1 pins, the DACs
    // muted, with the attenuators at the given per-channel volumes. If another stream
    // owns the DAC and 'preempt' is set, asks it to yield and waits for it
    // to do so; otherwise fails right away. Returns whether 'owner' owns the
    // DAC on return.
    // 'sampleRate' is the rate of the PCM the owner opens.
    bool claim(Owner owner, bool preempt, uint32_t sampleRate, float left, float right);
    // Whether another stream has asked the owner to yield. The owner checks
    // this before every write and releases the DAC when it is set.
    bool shouldYield(Owner owner);
    // Unmutes the DACs; called by the owner once its PCM runs.
    void unmute(Owner owner);
    // Mutes the DACs, waits for their soft mute (muteRampTime()), releases
    // the I2S1 pins and runs 'closePcm', which closes the owner's PCM,
    // before another stream can claim the DAC. Called by the owner while
    // its PCM still runs. For non-owners, only runs 'closePcm'.
    // 'closePcm' must not call back into the DacPath.
    void release(Owner owner, const std::function<void()>& closePcm = nullptr);
    // How long release() would wait for the soft mute now: the ramp from
    // the louder audible DAC's attenuation, at most kMaxMuteRamp. Zero for
    // non-owners and while muted.
    std::chrono::microseconds muteRampTime(Owner owner);
    // Sets the DAC attenuators if 'owner' owns the DAC (hardware volume of
    // bit-perfect playback): to the nearest 0.5 dB step, down to the
    // attenuators' floor (-127.5 dB). A volume of 0.0 mutes its DAC.
    void setVolume(Owner owner, float left, float right);
    // Runs 'change', which writes settings of the DACs, with the DACs
    // muted: if they are audible, mutes them and waits for the soft mute
    // first, and unmutes them after. The owner's stream goes on meanwhile
    // (its claims, unmutes and volume changes take effect once 'change'
    // returns). 'change' must not call back into the DacPath.
    void reconfigure(const std::function<void()>& change);

  private:
    struct Controls {
        struct mixer_ctl* i2sPins = nullptr;
        struct mixer_ctl* volumeRampRate = nullptr;
        struct mixer_ctl* mute[2] = {};
        struct mixer_ctl* volume[2] = {};
    };

    void resolveLocked() REQUIRES(mLock);
    void setMutedLocked(bool muted) REQUIRES(mLock);
    void setVolumeLocked(float left, float right) REQUIRES(mLock);
    // Brings the DACs' mutes and attenuators to what mMuted and mChannels
    // ask for.
    void applyLocked() REQUIRES(mLock);
    std::chrono::microseconds muteRampTimeLocked() REQUIRES(mLock);
    void setI2sPinsLocked(bool on) REQUIRES(mLock);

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
    // The rate of the owner's PCM, which the DACs' ramps follow.
    uint32_t mSampleRate GUARDED_BY(mLock) = 48000;
    // Whether the path is muted: from claim() to unmute(), and in release().
    bool mMuted GUARDED_BY(mLock) = true;
    // How many reconfigure() calls are changing the DACs: they stay muted
    // meanwhile.
    int mReconfiguring GUARDED_BY(mLock) = 0;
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
