/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_DacPath"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <thread>

#include <android-base/logging.h>
#include <tinyalsa/mixer.h>

#include "DacPath.h"

namespace aidl::android::hardware::audio::core::p30 {

namespace {

constexpr char kCardName[] = "mt-snd-card";
constexpr char kCardId[] = "[mtsndcard";
constexpr char kPcmStreamName[] = "Deep_Buffer_PLayback";

// Fallbacks match the dai_link order of the P30 kernel.
constexpr int kDefaultCard = 0;
constexpr int kDefaultDevice = 8;

// Controls of the card. The DAC controls carry the "DAC Left" / "DAC Right"
// prefixes of the two ES9018K2M components.
constexpr char kFrontEndHdClockCtl[] = "deep_buffer_dl_hd_Switch";
constexpr char kI2s1Ctl[] = "Audio_I2S1_Setting";
constexpr const char* kMuteCtls[2] = {"DAC Left Digital Playback Switch",
                                      "DAC Right Digital Playback Switch"};
constexpr const char* kVolumeCtls[2] = {"DAC Left Digital Playback Volume",
                                        "DAC Right Digital Playback Volume"};

// "Digital Playback Volume": 0 is -127.5 dB, 255 is 0 dB, 0.5 dB a step.
constexpr int kVolumeMax = 255;
constexpr float kVolumeStepsPerDb = 2.0f;

// How long a stream waits for the owner of the DAC to yield it. The owner
// checks for the request before every write, that is at least once per HAL
// buffer (about 43 ms).
constexpr auto kYieldTimeout = std::chrono::milliseconds(500);

int findCard() {
    std::ifstream cards("/proc/asound/cards");
    std::string line;
    while (std::getline(cards, line)) {
        int card;
        if (std::sscanf(line.c_str(), " %d [", &card) != 1) continue;
        if (line.find(kCardId) != std::string::npos ||
            line.find(kCardName) != std::string::npos) {
            return card;
        }
    }
    LOG(WARNING) << __func__ << ": " << kCardName << " not listed, using card " << kDefaultCard;
    return kDefaultCard;
}

int findPcm(int card) {
    std::ifstream pcms("/proc/asound/pcm");
    std::string line;
    while (std::getline(pcms, line)) {
        int c, d;
        if (std::sscanf(line.c_str(), "%d-%d:", &c, &d) != 2 || c != card) continue;
        if (line.find(kPcmStreamName) != std::string::npos &&
            line.find("playback") != std::string::npos) {
            return d;
        }
    }
    LOG(WARNING) << __func__ << ": " << kPcmStreamName << " not listed, using device "
                 << kDefaultDevice;
    return kDefaultDevice;
}

struct mixer_ctl* getCtl(struct mixer* mixer, const char* name) {
    struct mixer_ctl* ctl = mixer_get_ctl_by_name(mixer, name);
    if (ctl == nullptr) LOG(ERROR) << __func__ << ": no control \"" << name << "\"";
    return ctl;
}

void setAllValues(struct mixer_ctl* ctl, int value) {
    if (ctl == nullptr) return;
    for (unsigned int i = 0; i < mixer_ctl_get_num_values(ctl); ++i) {
        if (int err = mixer_ctl_set_value(ctl, i, value); err != 0) {
            LOG(ERROR) << __func__ << ": \"" << mixer_ctl_get_name(ctl) << "\"[" << i
                       << "] = " << value << " failed: " << err;
        }
    }
}

void setEnum(struct mixer_ctl* ctl, const char* value) {
    if (ctl == nullptr) return;
    if (int err = mixer_ctl_set_enum_by_string(ctl, value); err != 0) {
        LOG(ERROR) << __func__ << ": \"" << mixer_ctl_get_name(ctl) << "\" = " << value
                   << " failed: " << err;
    }
}

// Linear amplitude to an attenuator step, rounded to the nearest 0.5 dB.
int volumeToSteps(float volume) {
    if (!(volume > 0.0f)) return 0;
    const float db = 20.0f * std::log10(std::min(volume, 1.0f));
    return std::clamp(kVolumeMax + static_cast<int>(std::lround(db * kVolumeStepsPerDb)), 0,
                      kVolumeMax);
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
    mCard = findCard();
    mDevice = findPcm(mCard);
    LOG(INFO) << __func__ << ": DAC front end is card " << mCard << " device " << mDevice;
    mMixer = mixer_open(mCard);
    if (mMixer == nullptr) {
        LOG(ERROR) << __func__ << ": cannot open the mixer of card " << mCard
                   << ", the DAC will stay powered down";
        return;
    }
    mControls.frontEndHdClock = getCtl(mMixer, kFrontEndHdClockCtl);
    mControls.i2s1 = getCtl(mMixer, kI2s1Ctl);
    for (int i = 0; i < 2; ++i) {
        mControls.mute[i] = getCtl(mMixer, kMuteCtls[i]);
        mControls.volume[i] = getCtl(mMixer, kVolumeCtls[i]);
    }
    // Known state, also after a restart of the HAL: the front end on the
    // APLL ("HD") clock at every rate (the driver only forces it above
    // 48 kHz), DACs muted at 0 dB, the path powered down.
    setEnum(mControls.frontEndHdClock, "On");
    mMuted = false;
    setMutedLocked(true);
    setVolumeLocked(1.0f, 1.0f);
    setI2s1Locked(false);
}

alsa::DeviceProfile DacPath::getDeviceProfile() {
    std::lock_guard guard(mLock);
    resolveLocked();
    return {.card = mCard, .device = mDevice, .direction = PCM_OUT, .isExternal = false};
}

bool DacPath::claim(Owner owner, bool preempt, float left, float right) {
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
    setMutedLocked(true);
    setVolumeLocked(left, right);
    setI2s1Locked(true);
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

void DacPath::release(Owner owner) {
    {
        std::lock_guard guard(mLock);
        if (mOwner != owner) return;
        if (!mMuted) {
            setMutedLocked(true);
            std::this_thread::sleep_for(kMuteSettle);
        }
        setI2s1Locked(false);
        mOwner = nullptr;
    }
    mOwnerReleased.notify_all();
}

void DacPath::setVolume(Owner owner, float left, float right) {
    std::lock_guard guard(mLock);
    if (mOwner == owner) setVolumeLocked(left, right);
}

void DacPath::setMutedLocked(bool muted) {
    if (mMuted == muted) return;
    for (auto* ctl : mControls.mute) setAllValues(ctl, muted ? 0 : 1);
    mMuted = muted;
}

void DacPath::setVolumeLocked(float left, float right) {
    // Each DAC drives one channel; both of its internal channels (the two
    // values of the control) get that channel's attenuation.
    setAllValues(mControls.volume[0], volumeToSteps(left));
    setAllValues(mControls.volume[1], volumeToSteps(right));
}

void DacPath::setI2s1Locked(bool on) {
    // The kernel sequences the I2S1 pins, the DAC power and the anti-pop
    // switch behind this control.
    setEnum(mControls.i2s1, on ? "On" : "Off");
}

}  // namespace aidl::android::hardware::audio::core::p30
