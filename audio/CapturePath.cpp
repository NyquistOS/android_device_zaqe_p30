/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_CapturePath"

#include <utility>

#include <aidl/vendor/nyquist/hardware/audio/mic/IMic.h>
#include <android-base/logging.h>

#include "CapturePath.h"

using ::aidl::vendor::nyquist::hardware::audio::mic::HighPassFilter;
using ::aidl::vendor::nyquist::hardware::audio::mic::IMic;

namespace aidl::android::hardware::audio::core::p30 {

MicTuning unprocessedMicTuning() {
    return {.gainDb = IMic::UNPROCESSED_GAIN_DB, .highPassFilter = HighPassFilter::OFF};
}

CapturePath::CapturePath(std::shared_ptr<MicControls> controls, int card, int device)
    : mControls(std::move(controls)), mCard(card), mDevice(device) {
    std::lock_guard guard(mLock);
    LOG(INFO) << __func__ << ": capture front end is card " << mCard << " device " << mDevice;
    // Known state, also after a restart of the HAL, which may have left an
    // ADC powered up.
    mDriverRoute = driverRouteLocked();
    std::string error;
    if (!mControls->writeAdc(false, &error) || !mControls->writeUnusedAdcOff(&error) ||
        !mControls->writeRoute(mDriverRoute, &error) ||
        !mControls->writeTuning(mUserTuning, &error) ||
        !mControls->writeUplinkRoute(&error)) {
        LOG(ERROR) << __func__ << ": " << error;
    }
    mDriverTuning = mUserTuning;
}

MicTuning CapturePath::tuningLocked() const {
    return mOwner != nullptr && mUnprocessed ? unprocessedMicTuning() : mUserTuning;
}

MicRoute CapturePath::driverRouteLocked() const {
    switch (mRoute) {
        case MicRoute::kAutomatic:
            // A driver that does not follow the jack gets the input the
            // jack's report picks.
            if (mControls->followsJack()) return MicRoute::kAutomatic;
            return mHeadsetConnected ? MicRoute::kHeadset : MicRoute::kBuiltIn;
        case MicRoute::kHeadset:
            // With no headset, its input has no bias and records nothing:
            // the built-in microphone records instead, as Automatic would
            // have it.
            return mHeadsetConnected ? MicRoute::kHeadset : MicRoute::kBuiltIn;
        case MicRoute::kBuiltIn:
            break;
    }
    return mRoute;
}

bool CapturePath::applyRouteLocked(std::string* error) {
    const MicRoute route = driverRouteLocked();
    if (route == mDriverRoute) return true;
    if (!mControls->writeRoute(route, error)) return false;
    mDriverRoute = route;
    return true;
}

bool CapturePath::claim(Owner owner, bool preempt, MicRoute route, bool unprocessed,
                        uint32_t sampleRate) {
    {
        std::lock_guard claimGuard(mClaimLock);
        std::unique_lock lock(mLock);
        ::android::base::ScopedLockAssertion lockAssertion(mLock);
        if (mOwner != nullptr && mOwner != owner) {
            if (!preempt) return false;
            mYieldRequested = true;
            if (!mOwnerReleased.wait_for(lock, kYieldTimeout,
                                         [this]() REQUIRES(mLock) { return mOwner == nullptr; })) {
                LOG(ERROR) << __func__ << ": the recording stream does not yield the uplink";
                mYieldRequested = false;
                return false;
            }
        }
        mOwner = owner;
        mYieldRequested = false;
        mRoute = route;
        mUnprocessed = unprocessed;
        mSampleRate = sampleRate;
        const MicTuning tuning = tuningLocked();
        std::string error;
        // The input before the ADC powers up, so that it powers up once, on
        // the bias of that input.
        bool ok = applyRouteLocked(&error);
        if (ok && tuning != mDriverTuning) {
            ok = mControls->writeTuning(tuning, &error);
            if (ok) mDriverTuning = tuning;
        }
        if (ok) ok = mControls->writeAdc(true, &error);
        if (!ok) {
            LOG(ERROR) << __func__ << ": cannot set the uplink up: " << error;
            mControls->writeAdc(false, &error);
            mOwner = nullptr;
            mOwnerReleased.notify_all();
            return false;
        }
    }
    notify();
    return true;
}

bool CapturePath::shouldYield(Owner owner) {
    std::lock_guard guard(mLock);
    return mOwner == owner && mYieldRequested;
}

void CapturePath::release(Owner owner, const std::function<void()>& closePcm) {
    {
        std::lock_guard guard(mLock);
        if (mOwner != owner) {
            if (closePcm) closePcm();
            return;
        }
        if (closePcm) closePcm();
        std::string error;
        if (!mControls->writeAdc(false, &error)) LOG(ERROR) << __func__ << ": " << error;
        mOwner = nullptr;
        mSampleRate = 0;
        // Back to the user's tuning, which status() reports while idle.
        const MicTuning tuning = tuningLocked();
        if (tuning != mDriverTuning) {
            if (mControls->writeTuning(tuning, &error)) {
                mDriverTuning = tuning;
            } else {
                LOG(ERROR) << __func__ << ": " << error;
            }
        }
        mOwnerReleased.notify_all();
    }
    notify();
}

void CapturePath::setRoute(Owner owner, MicRoute route) {
    {
        std::lock_guard guard(mLock);
        if (mOwner != owner || mRoute == route) return;
        mRoute = route;
        std::string error;
        if (!applyRouteLocked(&error)) LOG(ERROR) << __func__ << ": " << error;
    }
    notify();
}

void CapturePath::setUnprocessed(Owner owner, bool unprocessed) {
    {
        std::lock_guard guard(mLock);
        if (mOwner != owner || mUnprocessed == unprocessed) return;
        mUnprocessed = unprocessed;
        const MicTuning tuning = tuningLocked();
        std::string error;
        if (tuning != mDriverTuning) {
            if (mControls->writeTuning(tuning, &error)) {
                mDriverTuning = tuning;
            } else {
                LOG(ERROR) << __func__ << ": " << error;
            }
        }
    }
    notify();
}

bool CapturePath::setUserTuning(const MicTuning& tuning, std::string* error) {
    std::lock_guard guard(mLock);
    const MicTuning previous = mUserTuning;
    mUserTuning = tuning;
    const MicTuning effective = tuningLocked();
    if (effective == mDriverTuning) return true;
    if (mControls->writeTuning(effective, error)) {
        mDriverTuning = effective;
        return true;
    }
    // Leave the driver as it was, not half-way.
    mUserTuning = previous;
    std::string restoreError;
    if (!mControls->writeTuning(mDriverTuning, &restoreError)) {
        LOG(ERROR) << __func__ << ": cannot restore the tuning: " << restoreError;
    }
    return false;
}

MicTuning CapturePath::userTuning() {
    std::lock_guard guard(mLock);
    return mUserTuning;
}

void CapturePath::setHeadsetConnected(bool connected) {
    {
        std::lock_guard guard(mLock);
        if (mHeadsetConnected == connected) return;
        mHeadsetConnected = connected;
        if (mOwner == nullptr) return;
        std::string error;
        if (!applyRouteLocked(&error)) LOG(ERROR) << __func__ << ": " << error;
    }
    notify();
}

void CapturePath::setMicMute(bool muted) {
    if (mMicMuted.exchange(muted) != muted) notify();
}

CapturePath::Status CapturePath::status() {
    std::lock_guard guard(mLock);
    Status status;
    status.muted = mMicMuted;
    if (mOwner == nullptr) return status;
    status.recording = true;
    switch (driverRouteLocked()) {
        case MicRoute::kBuiltIn:
            status.input = MicRoute::kBuiltIn;
            break;
        case MicRoute::kHeadset:
            status.input = MicRoute::kHeadset;
            break;
        case MicRoute::kAutomatic:
            // The codec follows the jack's microphone report, as the
            // framework does.
            status.input = mHeadsetConnected ? MicRoute::kHeadset : MicRoute::kBuiltIn;
            break;
    }
    status.sampleRate = mSampleRate;
    status.unprocessed = mUnprocessed;
    return status;
}

void CapturePath::setListener(std::function<void()> listener) {
    std::lock_guard guard(mListenerLock);
    mListener = std::move(listener);
}

void CapturePath::notify() {
    std::function<void()> listener;
    {
        std::lock_guard guard(mListenerLock);
        listener = mListener;
    }
    if (listener) listener();
}

}  // namespace aidl::android::hardware::audio::core::p30
