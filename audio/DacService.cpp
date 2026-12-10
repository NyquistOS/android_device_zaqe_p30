/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_DacService"

#include <unistd.h>

#include <algorithm>
#include <random>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/stringprintf.h>

#include "DacControls.h"
#include "DacService.h"
#include "DacSettingsRules.h"

using ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings;
using ::aidl::vendor::nyquist::hardware::audio::dac::DacStatus;
using ::aidl::vendor::nyquist::hardware::audio::dac::IDac;
using ::aidl::vendor::nyquist::hardware::audio::dac::IDacCallback;
using ::aidl::vendor::nyquist::hardware::audio::dac::Preset;

namespace aidl::android::hardware::audio::core::p30 {

namespace {

ndk::ScopedAStatus illegalArgument(const std::string& message) {
    return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT, message.c_str());
}

ndk::ScopedAStatus serviceError(int32_t code, const std::string& message) {
    return ndk::ScopedAStatus::fromServiceSpecificErrorWithMessage(code, message.c_str());
}

// Only the channel levels differ: they go through the attenuators, which
// ramp, and need no mute.
bool onlyLevelsDiffer(const DacSettings& a, DacSettings b) {
    b.leftLevel = a.leftLevel;
    b.rightLevel = a.rightLevel;
    return a == b;
}

}  // namespace

DacService::DacService(std::shared_ptr<CardMixer> mixer,
                       std::shared_ptr<PowerDownDelay> powerDownDelay, DacStore store,
                       Reconfigure reconfigure)
    : mMixer(std::move(mixer)),
      mPowerDownDelay(std::move(powerDownDelay)),
      mStore(std::move(store)),
      mReconfigure(std::move(reconfigure)),
      mDeathRecipient(AIBinder_DeathRecipient_new(&DacService::onCallbackDied)) {}

DacService::~DacService() {
    std::lock_guard guard(mCallbacksLock);
    for (const auto& callback : mCallbacks) {
        AIBinder_unlinkToDeath(callback->asBinder().get(), mDeathRecipient.get(), this);
    }
}

void DacService::start() {
    std::lock_guard guard(mLock);
    mState = mStore.load();
    mApplyPending = true;
    applyPendingLocked();
}

void DacService::applyPendingLocked() {
    if (!mApplyPending) return;
    std::string error;
    // The state of the driver is unknown: write everything.
    if (!applyLocked(std::nullopt, mState.settings, &error)) {
        LOG(ERROR) << __func__ << ": cannot apply the stored settings: " << error
                   << "; trying again at the next call";
        return;
    }
    if (!mPowerDownDelay->set(mState.idlePowerDownMs)) {
        LOG(ERROR) << __func__ << ": cannot set the idle power-down delay"
                   << "; trying again at the next call";
        return;
    }
    mApplyPending = false;
    LOG(INFO) << __func__ << ": stored settings applied, idle power-down after "
              << mState.idlePowerDownMs << " ms";
}

std::optional<DacSettings> DacService::readLocked(std::string* error) {
    DacSettings settings;
    if (!readDacSettings(*mMixer, &settings, error)) return std::nullopt;
    return settings;
}

bool DacService::applyLocked(const std::optional<DacSettings>& current, const DacSettings& target,
                             std::string* error) {
    if (current.has_value() && *current == target) return true;
    bool ok = false;
    const auto write = [&] {
        ok = writeDacSettings(*mMixer, target, error);
        if (!ok && current.has_value()) {
            // Leave the driver as it was, not half-way.
            std::string restoreError;
            if (!writeDacSettings(*mMixer, *current, &restoreError)) {
                LOG(ERROR) << __func__ << ": cannot restore the settings: " << restoreError;
            }
        }
    };
    if (current.has_value() && onlyLevelsDiffer(*current, target)) {
        write();
    } else {
        mReconfigure(write);
    }
    if (!ok) LOG(ERROR) << __func__ << ": " << *error;
    return ok;
}

ndk::ScopedAStatus DacService::applyAndStoreLocked(const DacSettings& target, DacSettings* result) {
    std::string error;
    std::optional<DacSettings> current = readLocked(&error);
    if (!current.has_value()) {
        LOG(WARNING) << __func__ << ": " << error << "; writing all of the settings";
    }
    if (!applyLocked(current, target, &error)) {
        notifyChanged();  // A failed restore may have changed something.
        return serviceError(IDac::ERROR_DRIVER, error);
    }
    // What the driver holds, should it differ from what was asked.
    std::optional<DacSettings> applied = readLocked(&error);
    if (!applied.has_value()) {
        LOG(ERROR) << __func__ << ": applied, but " << error;
        applied = target;
    }
    *result = *applied;
    auto status = storeLocked([&](DacState& state) { state.settings = *applied; });
    notifyChanged();
    return status;
}

ndk::ScopedAStatus DacService::storeLocked(const std::function<void(DacState&)>& change) {
    change(mState);
    if (!mStore.save(mState)) {
        return serviceError(IDac::ERROR_STORAGE, "cannot store the settings in " + mStore.path());
    }
    return ndk::ScopedAStatus::ok();
}

const Preset* DacService::findPresetLocked(const std::string& id) const {
    for (const Preset& preset : builtInPresets()) {
        if (preset.id == id) return &preset;
    }
    for (const Preset& preset : mState.userPresets) {
        if (preset.id == id) return &preset;
    }
    return nullptr;
}

std::string DacService::newPresetIdLocked() const {
    // 128 random bits: unique without a registry, also across exports and
    // imports between devices.
    std::random_device random;
    std::string id;
    do {
        id = "u-";
        for (int i = 0; i < 4; ++i) {
            id += ::android::base::StringPrintf("%08x", static_cast<uint32_t>(random()));
        }
    } while (findPresetLocked(id) != nullptr);
    return id;
}

ndk::ScopedAStatus DacService::getSettings(DacSettings* result) {
    std::lock_guard guard(mLock);
    applyPendingLocked();
    std::string error;
    std::optional<DacSettings> settings = readLocked(&error);
    if (!settings.has_value()) return serviceError(IDac::ERROR_DRIVER, error);
    *result = std::move(*settings);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DacService::setSettings(const DacSettings& settings, DacSettings* result) {
    if (auto invalid = validateDacSettings(settings)) return illegalArgument(*invalid);
    std::lock_guard guard(mLock);
    applyPendingLocked();
    return applyAndStoreLocked(settings, result);
}

ndk::ScopedAStatus DacService::getStatus(DacStatus* result) {
    std::lock_guard guard(mLock);
    *result = readDacStatus(*mMixer);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DacService::getPresets(std::vector<Preset>* result) {
    std::lock_guard guard(mLock);
    *result = builtInPresets();
    result->insert(result->end(), mState.userPresets.begin(), mState.userPresets.end());
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DacService::getActivePresetId(std::optional<std::string>* result) {
    std::lock_guard guard(mLock);
    applyPendingLocked();
    std::string error;
    std::optional<DacSettings> settings = readLocked(&error);
    if (!settings.has_value()) return serviceError(IDac::ERROR_DRIVER, error);
    result->reset();
    for (const Preset& preset : builtInPresets()) {
        if (sameSound(preset.settings, *settings)) {
            *result = preset.id;
            return ndk::ScopedAStatus::ok();
        }
    }
    for (const Preset& preset : mState.userPresets) {
        if (sameSound(preset.settings, *settings)) {
            *result = preset.id;
            return ndk::ScopedAStatus::ok();
        }
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DacService::applyPreset(const std::string& id, DacSettings* result) {
    std::lock_guard guard(mLock);
    applyPendingLocked();
    const Preset* preset = findPresetLocked(id);
    if (preset == nullptr) return serviceError(IDac::ERROR_NO_SUCH_PRESET, "no preset " + id);
    DacSettings target = preset->settings;
    if (!target.customFilter.has_value()) {
        // Keep the coefficients that are loaded, for CUSTOM later.
        std::string error;
        std::optional<DacSettings> current = readLocked(&error);
        if (!current.has_value()) return serviceError(IDac::ERROR_DRIVER, error);
        target.customFilter = current->customFilter;
    }
    return applyAndStoreLocked(target, result);
}

ndk::ScopedAStatus DacService::createPreset(const std::string& name, const DacSettings& settings,
                                            Preset* result) {
    if (auto invalid = validatePresetName(name)) return illegalArgument(*invalid);
    if (auto invalid = validateDacSettings(settings)) return illegalArgument(*invalid);
    std::lock_guard guard(mLock);
    if (mState.userPresets.size() >= static_cast<size_t>(IDac::MAX_USER_PRESETS)) {
        return serviceError(IDac::ERROR_TOO_MANY_PRESETS, "too many presets");
    }
    for (const Preset& preset : mState.userPresets) {
        if (preset.name == name) {
            return serviceError(IDac::ERROR_NAME_TAKEN, "a preset is named " + name);
        }
    }
    Preset preset;
    preset.id = newPresetIdLocked();
    preset.name = name;
    preset.builtIn = false;
    preset.settings = presetSettings(settings);
    auto status = storeLocked([&](DacState& state) { state.userPresets.push_back(preset); });
    if (!status.isOk()) {
        // Nothing to keep in memory either: a preset that vanishes at the
        // next restart would surprise the user.
        mState.userPresets.pop_back();
        return status;
    }
    *result = std::move(preset);
    notifyChanged();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DacService::renamePreset(const std::string& id, const std::string& name) {
    if (auto invalid = validatePresetName(name)) return illegalArgument(*invalid);
    std::lock_guard guard(mLock);
    const Preset* preset = findPresetLocked(id);
    if (preset == nullptr) return serviceError(IDac::ERROR_NO_SUCH_PRESET, "no preset " + id);
    if (preset->builtIn) {
        return serviceError(IDac::ERROR_BUILT_IN_PRESET, id + " is a built-in preset");
    }
    if (preset->name == name) return ndk::ScopedAStatus::ok();
    for (const Preset& other : mState.userPresets) {
        if (other.name == name) {
            return serviceError(IDac::ERROR_NAME_TAKEN, "a preset is named " + name);
        }
    }
    const DacState previous = mState;
    auto status = storeLocked([&](DacState& state) {
        for (Preset& p : state.userPresets) {
            if (p.id == id) p.name = name;
        }
    });
    if (!status.isOk()) {
        mState = previous;
        return status;
    }
    notifyChanged();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DacService::deletePreset(const std::string& id) {
    std::lock_guard guard(mLock);
    const Preset* preset = findPresetLocked(id);
    if (preset == nullptr) return serviceError(IDac::ERROR_NO_SUCH_PRESET, "no preset " + id);
    if (preset->builtIn) {
        return serviceError(IDac::ERROR_BUILT_IN_PRESET, id + " is a built-in preset");
    }
    const DacState previous = mState;
    auto status = storeLocked([&](DacState& state) {
        std::erase_if(state.userPresets, [&](const Preset& p) { return p.id == id; });
    });
    if (!status.isOk()) {
        mState = previous;
        return status;
    }
    notifyChanged();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DacService::getIdlePowerDownMs(int32_t* result) {
    std::lock_guard guard(mLock);
    applyPendingLocked();
    if (!mPowerDownDelay->get(result)) {
        return serviceError(IDac::ERROR_DRIVER, "cannot read the power-down delay");
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DacService::setIdlePowerDownMs(int32_t ms) {
    if (ms < 0 || ms > IDac::IDLE_POWER_DOWN_MAX_MS) {
        return illegalArgument("the delay must be in [0, " +
                               std::to_string(IDac::IDLE_POWER_DOWN_MAX_MS) + "] ms");
    }
    std::lock_guard guard(mLock);
    applyPendingLocked();
    if (!mPowerDownDelay->set(ms)) {
        // Some links may have taken it: put back what is stored.
        mPowerDownDelay->set(mState.idlePowerDownMs);
        notifyChanged();
        return serviceError(IDac::ERROR_DRIVER, "cannot set the power-down delay");
    }
    auto status = storeLocked([&](DacState& state) { state.idlePowerDownMs = ms; });
    notifyChanged();
    return status;
}

ndk::ScopedAStatus DacService::registerCallback(const std::shared_ptr<IDacCallback>& callback) {
    if (callback == nullptr) return illegalArgument("no callback");
    std::lock_guard guard(mCallbacksLock);
    const auto same = [&](const auto& c) { return c->asBinder() == callback->asBinder(); };
    if (std::any_of(mCallbacks.begin(), mCallbacks.end(), same)) return ndk::ScopedAStatus::ok();
    // A callback in this process (the tests') cannot die on its own.
    const binder_status_t linked =
            AIBinder_linkToDeath(callback->asBinder().get(), mDeathRecipient.get(), this);
    if (linked != STATUS_OK && linked != STATUS_INVALID_OPERATION) {
        return ndk::ScopedAStatus::fromStatus(linked);
    }
    mCallbacks.push_back(callback);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus DacService::unregisterCallback(const std::shared_ptr<IDacCallback>& callback) {
    if (callback == nullptr) return illegalArgument("no callback");
    std::lock_guard guard(mCallbacksLock);
    const auto same = [&](const auto& c) { return c->asBinder() == callback->asBinder(); };
    const auto it = std::find_if(mCallbacks.begin(), mCallbacks.end(), same);
    if (it == mCallbacks.end()) return ndk::ScopedAStatus::ok();
    AIBinder_unlinkToDeath((*it)->asBinder().get(), mDeathRecipient.get(), this);
    mCallbacks.erase(it);
    return ndk::ScopedAStatus::ok();
}

void DacService::notifyChanged() {
    std::vector<std::shared_ptr<IDacCallback>> callbacks;
    {
        std::lock_guard guard(mCallbacksLock);
        callbacks = mCallbacks;
    }
    for (const auto& callback : callbacks) {
        if (auto status = callback->onChanged(); !status.isOk()) {
            LOG(WARNING) << __func__ << ": " << status.getDescription();
        }
    }
}

void DacService::onCallbackDied(void* cookie) {
    static_cast<DacService*>(cookie)->removeDeadCallbacks();
}

void DacService::removeDeadCallbacks() {
    std::lock_guard guard(mCallbacksLock);
    std::erase_if(mCallbacks, [](const auto& c) { return !AIBinder_isAlive(c->asBinder().get()); });
}

binder_status_t DacService::dump(int fd, const char**, uint32_t) {
    std::string text;
    {
        std::lock_guard guard(mLock);
        std::string error;
        std::optional<DacSettings> settings = readLocked(&error);
        text += "Applied: " + (settings ? settings->toString() : error) + "\n";
        text += "Stored: " + mState.settings.toString() + "\n";
        text += "Apply pending: " + std::string(mApplyPending ? "yes" : "no") + "\n";
        text += "Idle power-down: " + std::to_string(mState.idlePowerDownMs) + " ms\n";
        text += "Status: " + readDacStatus(*mMixer).toString() + "\n";
        text += "User presets: " + std::to_string(mState.userPresets.size()) + "\n";
        for (const Preset& preset : mState.userPresets) {
            text += "  " + preset.id + " \"" + preset.name + "\"\n";
        }
        text += "Store: " + mStore.path() + "\n";
    }
    {
        std::lock_guard guard(mCallbacksLock);
        text += "Callbacks: " + std::to_string(mCallbacks.size()) + "\n";
    }
    return ::android::base::WriteStringToFd(text, fd) ? STATUS_OK : STATUS_UNKNOWN_ERROR;
}

}  // namespace aidl::android::hardware::audio::core::p30
