/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <aidl/vendor/nyquist/hardware/audio/dac/BnDac.h>
#include <android-base/thread_annotations.h>

#include "CardMixer.h"
#include "DacStore.h"
#include "PowerDownDelay.h"

namespace aidl::android::hardware::audio::core::p30 {

// IDac: the user's settings of the DACs, kept in a DacStore and applied
// through the driver's controls (DacControls), and the presets of them.
//
// The settings are applied at start(), when the HAL starts (at boot and
// after every restart); the driver keeps them through the DACs' power
// cycles, restoring its register cache at every power-up.
class DacService final : public ::aidl::vendor::nyquist::hardware::audio::dac::BnDac {
  public:
    // Runs the function it is given with the DACs muted if they play
    // (DacPath::reconfigure()).
    using Reconfigure = std::function<void(const std::function<void()>&)>;

    DacService(std::shared_ptr<CardMixer> mixer, std::shared_ptr<PowerDownDelay> powerDownDelay,
               DacStore store, Reconfigure reconfigure);
    ~DacService() override;

    // Loads the stored state and applies it. If the driver cannot take it
    // now, every call of the interface tries again until it does.
    void start();

    ndk::ScopedAStatus getSettings(
            ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings* result) override;
    ndk::ScopedAStatus setSettings(
            const ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings& settings,
            ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings* result) override;
    ndk::ScopedAStatus getStatus(
            ::aidl::vendor::nyquist::hardware::audio::dac::DacStatus* result) override;
    ndk::ScopedAStatus getPresets(
            std::vector<::aidl::vendor::nyquist::hardware::audio::dac::Preset>* result) override;
    ndk::ScopedAStatus getActivePresetId(std::optional<std::string>* result) override;
    ndk::ScopedAStatus applyPreset(
            const std::string& id,
            ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings* result) override;
    ndk::ScopedAStatus createPreset(
            const std::string& name,
            const ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings& settings,
            ::aidl::vendor::nyquist::hardware::audio::dac::Preset* result) override;
    ndk::ScopedAStatus renamePreset(const std::string& id, const std::string& name) override;
    ndk::ScopedAStatus deletePreset(const std::string& id) override;
    ndk::ScopedAStatus getIdlePowerDownMs(int32_t* result) override;
    ndk::ScopedAStatus setIdlePowerDownMs(int32_t ms) override;
    ndk::ScopedAStatus registerCallback(
            const std::shared_ptr<::aidl::vendor::nyquist::hardware::audio::dac::IDacCallback>&
                    callback) override;
    ndk::ScopedAStatus unregisterCallback(
            const std::shared_ptr<::aidl::vendor::nyquist::hardware::audio::dac::IDacCallback>&
                    callback) override;

    binder_status_t dump(int fd, const char** args, uint32_t numArgs) override;

  private:
    using DacSettings = ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings;
    using Preset = ::aidl::vendor::nyquist::hardware::audio::dac::Preset;

    // Applies the stored state if start() could not.
    void applyPendingLocked() REQUIRES(mLock);
    // Brings the driver from 'current' (nullopt if unknown) to 'target',
    // muting the DACs around anything but a change of the channel levels,
    // which ramp. Restores 'current' if the driver refuses part of it.
    bool applyLocked(const std::optional<DacSettings>& current, const DacSettings& target,
                     std::string* error) REQUIRES(mLock);
    // Applies 'target', stores what the driver then holds, and returns it.
    ndk::ScopedAStatus applyAndStoreLocked(const DacSettings& target, DacSettings* result)
            REQUIRES(mLock);
    std::optional<DacSettings> readLocked(std::string* error) REQUIRES(mLock);
    // Makes 'change' to mState and stores it. mState keeps the change even
    // if the store fails (applied settings stay in effect until the HAL
    // restarts); callers that change only stored data put it back.
    ndk::ScopedAStatus storeLocked(const std::function<void(DacState&)>& change) REQUIRES(mLock);
    const Preset* findPresetLocked(const std::string& id) const REQUIRES(mLock);
    std::string newPresetIdLocked() const REQUIRES(mLock);

    void notifyChanged();
    static void onCallbackDied(void* cookie);
    void removeDeadCallbacks();

    const std::shared_ptr<CardMixer> mMixer;
    const std::shared_ptr<PowerDownDelay> mPowerDownDelay;
    const DacStore mStore;
    const Reconfigure mReconfigure;

    std::mutex mLock;
    DacState mState GUARDED_BY(mLock);
    // Whether mState still has to be applied (start() failed).
    bool mApplyPending GUARDED_BY(mLock) = false;

    // Separate from mLock: callbacks are called without it, so that a
    // local one may call back into the service.
    std::mutex mCallbacksLock;
    std::vector<std::shared_ptr<::aidl::vendor::nyquist::hardware::audio::dac::IDacCallback>>
            mCallbacks GUARDED_BY(mCallbacksLock);
    ndk::ScopedAIBinder_DeathRecipient mDeathRecipient;
};

}  // namespace aidl::android::hardware::audio::core::p30
