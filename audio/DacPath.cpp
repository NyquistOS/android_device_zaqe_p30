/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_DacPath"

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>

#include <android-base/logging.h>
#include <tinyalsa/mixer.h>

#include "DacPath.h"
#include "SoundCard.h"

namespace aidl::android::hardware::audio::core::p30 {

namespace {

// Controls of the card. The DAC controls are the ES9018K2M component's, with
// its "DAC" prefix, per channel ("Left", "Right"). The others (filters,
// DPLL, master trim, THD compensation, balance) are the user's settings,
// which DacService writes through reconfigure(). The I2S pins' mux and the
// front end's routing are the card layout's (SoundCard.h).
constexpr char kVolumeRampRateCtl[] = "DAC Volume Ramp Rate";
constexpr const char* kMuteCtls[2] = {"DAC Left Digital Playback Switch",
                                      "DAC Right Digital Playback Switch"};
constexpr const char* kVolumeCtls[2] = {"DAC Left Digital Playback Volume",
                                        "DAC Right Digital Playback Volume"};

// How long a stream waits for the owner of the DAC to yield it. The owner
// checks for the request before every write, that is at least once per HAL
// buffer (about 43 ms), and then waits for its soft mute (at most
// DacPath::kMaxMuteRamp).
constexpr auto kYieldTimeout = std::chrono::milliseconds(1000);

struct mixer_ctl* getCtl(struct mixer* mixer, const char* name) {
    struct mixer_ctl* ctl = mixer_get_ctl_by_name(mixer, name);
    if (ctl == nullptr) LOG(ERROR) << __func__ << ": no control \"" << name << "\"";
    return ctl;
}

// Returns whether every value was set.
bool setAllValues(struct mixer_ctl* ctl, int value) {
    if (ctl == nullptr) return false;
    bool ok = true;
    for (unsigned int i = 0; i < mixer_ctl_get_num_values(ctl); ++i) {
        if (int err = mixer_ctl_set_value(ctl, i, value); err != 0) {
            LOG(ERROR) << __func__ << ": \"" << mixer_ctl_get_name(ctl) << "\"[" << i
                       << "] = " << value << " failed: " << err;
            ok = false;
        }
    }
    return ok;
}

void setEnum(struct mixer_ctl* ctl, const char* value) {
    if (ctl == nullptr) return;
    if (int err = mixer_ctl_set_enum_by_string(ctl, value); err != 0) {
        LOG(ERROR) << __func__ << ": \"" << mixer_ctl_get_name(ctl) << "\" = " << value
                   << " failed: " << err;
    }
}

}  // namespace

DacPath::DacPath() {
    std::lock_guard guard(mLock);
    resolveLocked();
}

DacPath::~DacPath() {
    std::lock_guard guard(mLock);
    if (mMixer != nullptr) mixer_close(mMixer);
}

void DacPath::resolveLocked() {
    if (mResolved) return;
    mResolved = true;
    const SoundCard& soundCard = findSoundCard();
    const SoundCardLayout& layout = *soundCard.layout;
    mCard = soundCard.card;
    mDevice = findSoundPcm(mCard, layout.dacStream, false /*capture*/, layout.dacFallbackDevice);
    LOG(INFO) << __func__ << ": DAC front end is card " << mCard << " device " << mDevice;
    mMixer = mixer_open(mCard);
    if (mMixer == nullptr) {
        LOG(ERROR) << __func__ << ": cannot open the mixer of card " << mCard
                   << ", the DAC stays muted";
        return;
    }
    if (layout.i2sPinsCtl != nullptr) mControls.i2sPins = getCtl(mMixer, layout.i2sPinsCtl);
    // The front end's route to the DACs' I2S engine: DAPM powers the path
    // from the stream on it.
    for (const std::string& route : layout.dacRouteCtls) {
        setAllValues(getCtl(mMixer, route.c_str()), 1);
    }
    mControls.volumeRampRate = getCtl(mMixer, kVolumeRampRateCtl);
    for (int i = 0; i < 2; ++i) {
        mControls.mute[i] = getCtl(mMixer, kMuteCtls[i]);
        mControls.volume[i] = getCtl(mMixer, kVolumeCtls[i]);
    }
    // Known state, also after a restart of the HAL: DACs muted at 0 dB,
    // the I2S pins released where the HAL muxes them. The controls' state
    // is unknown: write all of them. (The front end always runs from the
    // audio PLL: the kernel has no clock switch for it.)
    mDacMuted = {false, false};
    mDacStep = {-1, -1};
    mMuted = true;
    setVolumeLocked(1.0f, 1.0f);
    setI2sPinsLocked(false);
}

alsa::DeviceProfile DacPath::getDeviceProfile() {
    std::lock_guard guard(mLock);
    resolveLocked();
    return {.card = mCard, .device = mDevice, .direction = PCM_OUT, .isExternal = false};
}

bool DacPath::claim(Owner owner, bool preempt, uint32_t sampleRate, float left, float right) {
    std::unique_lock claimLock(mClaimLock, std::defer_lock);
    if (preempt) {
        claimLock.lock();
    } else if (!claimLock.try_lock()) {
        return false;  // Another stream is taking the DAC.
    }
    std::unique_lock lock(mLock);
    ::android::base::ScopedLockAssertion lockAssertion(mLock);
    resolveLocked();
    if (mOwner == owner) return true;
    if (mOwner != nullptr) {
        if (!preempt) return false;
        LOG(INFO) << __func__ << ": asking the current stream to yield the DAC";
        mYieldRequested = true;
        if (!mOwnerReleased.wait_for(lock, kYieldTimeout, [this]() REQUIRES(mLock) {
                return mOwner == nullptr;
            })) {
            LOG(ERROR) << __func__ << ": the current stream did not yield the DAC";
            mYieldRequested = false;
            return false;
        }
    }
    mOwner = owner;
    mYieldRequested = false;
    mSampleRate = sampleRate;
    setMutedLocked(true);
    setVolumeLocked(left, right);
    setI2sPinsLocked(true);
    return true;
}

bool DacPath::shouldYield(Owner owner) {
    std::lock_guard guard(mLock);
    return mOwner == owner && mYieldRequested;
}

void DacPath::unmute(Owner owner) {
    std::lock_guard guard(mLock);
    if (mOwner == owner) setMutedLocked(false);
}

void DacPath::release(Owner owner, const std::function<void()>& closePcm) {
    {
        std::lock_guard guard(mLock);
        if (mOwner != owner) {
            if (closePcm) closePcm();
            return;
        }
        const std::chrono::microseconds ramp = muteRampTimeLocked();
        setMutedLocked(true);
        std::this_thread::sleep_for(ramp);
        setI2sPinsLocked(false);
        // Closed before a waiting claim() returns: the front end and the
        // audio PLL are free when the next owner opens the PCM.
        if (closePcm) closePcm();
        mOwner = nullptr;
    }
    mOwnerReleased.notify_all();
}

std::chrono::microseconds DacPath::muteRampTime(Owner owner) {
    std::lock_guard guard(mLock);
    return mOwner == owner ? muteRampTimeLocked() : std::chrono::microseconds(0);
}

void DacPath::setVolume(Owner owner, float left, float right) {
    std::lock_guard guard(mLock);
    if (mOwner == owner) setVolumeLocked(left, right);
}

void DacPath::reconfigure(const std::function<void()>& change) {
    std::chrono::microseconds ramp{0};
    {
        std::lock_guard guard(mLock);
        // Only the time a mute takes that starts now; zero if the DACs are
        // muted already.
        ramp = muteRampTimeLocked();
        ++mReconfiguring;
        applyLocked();
    }
    // Neither the ramp nor the change holds the lock: the owner's writes,
    // which check for yield requests under it, go on.
    std::this_thread::sleep_for(ramp);
    change();
    std::lock_guard guard(mLock);
    --mReconfiguring;
    applyLocked();
}

void DacPath::setMutedLocked(bool muted) {
    mMuted = muted;
    applyLocked();
}

void DacPath::setVolumeLocked(float left, float right) {
    mChannels = {dacChannelSetting(left), dacChannelSetting(right)};
    applyLocked();
}

void DacPath::applyLocked() {
    // Each DAC drives one channel; both of its internal channels (the two
    // values of a control) get that channel's settings. A DAC is muted
    // before anything else changes, its attenuator set while it is muted
    // or before it unmutes; an attenuator change while it plays ramps.
    for (size_t i = 0; i < mChannels.size(); ++i) {
        const DacChannelSetting& channel = mChannels[i];
        const bool muted = mMuted || mReconfiguring > 0 || channel.muted;
        if (muted && !mDacMuted[i]) {
            setAllValues(mControls.mute[i], 0);
            mDacMuted[i] = true;
        }
        // A muted volume leaves the attenuator where it is.
        if (!channel.muted && mDacStep[i] != channel.step) {
            mDacStep[i] = setAllValues(mControls.volume[i], channel.step) ? channel.step : -1;
        }
        if (!muted && mDacMuted[i]) {
            setAllValues(mControls.mute[i], 1);
            mDacMuted[i] = false;
        }
    }
}

std::chrono::microseconds DacPath::muteRampTimeLocked() {
    // The soft mute ramps from the attenuation of each DAC (the user's
    // balance only lowers it) to -inf.
    int steps = 0;
    for (size_t i = 0; i < mDacMuted.size(); ++i) {
        if (mDacMuted[i]) continue;
        steps = std::max(steps, mDacStep[i] < 0 ? kDacVolumeMaxStep : mDacStep[i]);
    }
    if (steps == 0) return std::chrono::microseconds(0);
    // The user may change the rate at any time: read it every time.
    int rampRate = mControls.volumeRampRate != nullptr
                           ? mixer_ctl_get_value(mControls.volumeRampRate, 0)
                           : -1;
    if (rampRate < 0 || rampRate > kDacVolumeRampRateMax) {
        LOG(ERROR) << __func__ << ": cannot read \"" << kVolumeRampRateCtl
                   << "\", assuming the default";
        rampRate = kDacVolumeRampRateDefault;
    }
    return std::min<std::chrono::microseconds>(dacRampTime(steps, rampRate, mSampleRate),
                                               kMaxMuteRamp);
}

void DacPath::setI2sPinsLocked(bool on) {
    // Only the pin mux, where the card has one: DAPM powers the DACs and the
    // output switch, from the stream on the link and the jack.
    setEnum(mControls.i2sPins, on ? "On" : "Off");
}

}  // namespace aidl::android::hardware::audio::core::p30
