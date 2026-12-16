/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_MicService"

#include <algorithm>

#include <aidl/vendor/nyquist/hardware/audio/mic/IMic.h>
#include <android-base/file.h>
#include <android-base/logging.h>

#include "MicService.h"

using ::aidl::vendor::nyquist::hardware::audio::mic::IMic;
using ::aidl::vendor::nyquist::hardware::audio::mic::IMicCallback;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicBiasVoltage;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicInput;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicSettings;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicStatus;

namespace aidl::android::hardware::audio::core::p30 {

namespace {

ndk::ScopedAStatus illegalArgument(const std::string& message) {
    return ndk::ScopedAStatus::fromExceptionCodeWithMessage(EX_ILLEGAL_ARGUMENT, message.c_str());
}

ndk::ScopedAStatus serviceError(int32_t code, const std::string& message) {
    return ndk::ScopedAStatus::fromServiceSpecificErrorWithMessage(code, message.c_str());
}

MicTuning tuningOf(const MicSettings& s) {
    return {.gainDb = s.gainDb, .highPassFilter = s.highPassFilter};
}

MicInput inputOf(const CapturePath::Status& status) {
    if (!status.recording) return MicInput::NONE;
    return status.input == MicRoute::kHeadset ? MicInput::HEADSET : MicInput::BUILT_IN;
}

}  // namespace

MicService::MicService(std::shared_ptr<MicControls> controls,
                       std::shared_ptr<CapturePath> capturePath, MicStore store)
    : mControls(std::move(controls)),
      mCapturePath(std::move(capturePath)),
      mStore(std::move(store)),
      mDeathRecipient(AIBinder_DeathRecipient_new(&MicService::onCallbackDied)) {
    mCapturePath->setListener([this] { notifyChanged(); });
}

MicService::~MicService() {
    mCapturePath->setListener(nullptr);
    std::lock_guard guard(mCallbacksLock);
    for (const auto& callback : mCallbacks) {
        AIBinder_unlinkToDeath(callback->asBinder().get(), mDeathRecipient.get(), this);
    }
}

void MicService::start() {
    std::lock_guard guard(mLock);
    mSettings = mStore.load();
    std::string error;
    // The driver holds its own defaults until now.
    if (!applyLocked(MicSettings{}, mSettings, &error)) {
        LOG(ERROR) << __func__ << ": cannot apply the stored settings yet: " << error;
        mApplyPending = true;
    }
}

void MicService::applyPendingLocked() {
    if (!mApplyPending) return;
    std::string error;
    if (applyLocked(MicSettings{}, mSettings, &error)) {
        LOG(INFO) << __func__ << ": applied the stored settings";
        mApplyPending = false;
    } else {
        LOG(ERROR) << __func__ << ": " << error;
    }
}

bool MicService::applyLocked(const MicSettings& current, const MicSettings& target,
                             std::string* error) {
    if (!mCapturePath->setUserTuning(tuningOf(target), error)) return false;
    if (!mControls->writeBias(target.builtInMicBias, error)) {
        std::string restoreError;
        if (!mCapturePath->setUserTuning(tuningOf(current), &restoreError) ||
            !mControls->writeBias(current.builtInMicBias, &restoreError)) {
            LOG(ERROR) << __func__ << ": cannot restore the settings: " << restoreError;
        }
        return false;
    }
    return true;
}

ndk::ScopedAStatus MicService::getSettings(MicSettings* result) {
    std::lock_guard guard(mLock);
    applyPendingLocked();
    *result = mSettings;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus MicService::setSettings(const MicSettings& settings, MicSettings* result) {
    if (auto invalid = validateMicSettings(settings)) return illegalArgument(*invalid);
    ndk::ScopedAStatus status = ndk::ScopedAStatus::ok();
    {
        std::lock_guard guard(mLock);
        applyPendingLocked();
        std::string error;
        if (settings != mSettings) {
            if (!applyLocked(mSettings, settings, &error)) {
                LOG(ERROR) << __func__ << ": " << error;
                return serviceError(IMic::ERROR_DRIVER, error);
            }
            mSettings = settings;
            // Settings the user gave count, whether or not stored ones were
            // ever applied.
            mApplyPending = false;
            if (!mStore.save(mSettings)) {
                status = serviceError(IMic::ERROR_STORAGE, "cannot store " + mStore.path());
            }
        }
        *result = mSettings;
    }
    notifyChanged();
    return status;
}

ndk::ScopedAStatus MicService::getStatus(MicStatus* result) {
    {
        std::lock_guard guard(mLock);
        applyPendingLocked();
    }
    const CapturePath::Status path = mCapturePath->status();
    MicStatus status;
    status.input = inputOf(path);
    status.sampleRateHz = static_cast<int32_t>(path.sampleRate);
    status.unprocessed = path.unprocessed;
    status.muted = path.muted;
    MicTuning tuning;
    std::string error;
    if (mControls->readTuning(&tuning, &error)) {
        status.gainDb = tuning.gainDb;
        status.highPassFilter = tuning.highPassFilter;
    } else {
        LOG(ERROR) << __func__ << ": " << error;
    }
    MicBiasVoltage bias;
    if (mControls->readBias(&bias, &error)) {
        status.builtInMicBias = bias;
    } else {
        LOG(ERROR) << __func__ << ": " << error;
    }
    *result = status;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus MicService::registerCallback(const std::shared_ptr<IMicCallback>& callback) {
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

ndk::ScopedAStatus MicService::unregisterCallback(const std::shared_ptr<IMicCallback>& callback) {
    if (callback == nullptr) return illegalArgument("no callback");
    std::lock_guard guard(mCallbacksLock);
    const auto same = [&](const auto& c) { return c->asBinder() == callback->asBinder(); };
    const auto it = std::find_if(mCallbacks.begin(), mCallbacks.end(), same);
    if (it == mCallbacks.end()) return ndk::ScopedAStatus::ok();
    AIBinder_unlinkToDeath((*it)->asBinder().get(), mDeathRecipient.get(), this);
    mCallbacks.erase(it);
    return ndk::ScopedAStatus::ok();
}

void MicService::notifyChanged() {
    std::vector<std::shared_ptr<IMicCallback>> callbacks;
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

void MicService::onCallbackDied(void* cookie) {
    static_cast<MicService*>(cookie)->removeDeadCallbacks();
}

void MicService::removeDeadCallbacks() {
    std::lock_guard guard(mCallbacksLock);
    std::erase_if(mCallbacks, [](const auto& c) { return !AIBinder_isAlive(c->asBinder().get()); });
}

binder_status_t MicService::dump(int fd, const char**, uint32_t) {
    std::string text;
    {
        std::lock_guard guard(mLock);
        text += "Stored: " + mSettings.toString() + "\n";
        text += "Apply pending: " + std::string(mApplyPending ? "yes" : "no") + "\n";
        text += "Store: " + mStore.path() + "\n";
    }
    MicStatus status;
    getStatus(&status);
    text += "Status: " + status.toString() + "\n";
    {
        std::lock_guard guard(mCallbacksLock);
        text += "Callbacks: " + std::to_string(mCallbacks.size()) + "\n";
    }
    return ::android::base::WriteStringToFd(text, fd) ? STATUS_OK : STATUS_UNKNOWN_ERROR;
}

}  // namespace aidl::android::hardware::audio::core::p30
