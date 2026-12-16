/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <memory>
#include <mutex>
#include <vector>

#include <aidl/vendor/nyquist/hardware/audio/mic/BnMic.h>
#include <android-base/thread_annotations.h>

#include "CapturePath.h"
#include "MicControls.h"
#include "MicStore.h"

namespace aidl::android::hardware::audio::core::p30 {

// IMic: the user's settings of the microphones, kept in a MicStore. The
// gain and filter go to the CapturePath, which applies them to processed
// recordings; the bias goes to the codec at once. The preference is only
// kept: the NyquistOS audio settings apply it to the framework's routing.
class MicService final : public ::aidl::vendor::nyquist::hardware::audio::mic::BnMic {
  public:
    MicService(std::shared_ptr<MicControls> controls, std::shared_ptr<CapturePath> capturePath,
               MicStore store);
    ~MicService() override;

    // Loads the stored settings and applies them. If the driver cannot take
    // them now, every call of the interface tries again until it does.
    void start();

    ndk::ScopedAStatus getSettings(
            ::aidl::vendor::nyquist::hardware::audio::mic::MicSettings* result) override;
    ndk::ScopedAStatus setSettings(
            const ::aidl::vendor::nyquist::hardware::audio::mic::MicSettings& settings,
            ::aidl::vendor::nyquist::hardware::audio::mic::MicSettings* result) override;
    ndk::ScopedAStatus getStatus(
            ::aidl::vendor::nyquist::hardware::audio::mic::MicStatus* result) override;
    ndk::ScopedAStatus registerCallback(
            const std::shared_ptr<::aidl::vendor::nyquist::hardware::audio::mic::IMicCallback>&
                    callback) override;
    ndk::ScopedAStatus unregisterCallback(
            const std::shared_ptr<::aidl::vendor::nyquist::hardware::audio::mic::IMicCallback>&
                    callback) override;

    binder_status_t dump(int fd, const char** args, uint32_t numArgs) override;

  private:
    using MicSettings = ::aidl::vendor::nyquist::hardware::audio::mic::MicSettings;

    // Brings the driver to 'target'; restores 'current' if the driver
    // refuses part of it.
    bool applyLocked(const MicSettings& current, const MicSettings& target, std::string* error)
            REQUIRES(mLock);
    void applyPendingLocked() REQUIRES(mLock);

    void notifyChanged();
    static void onCallbackDied(void* cookie);
    void removeDeadCallbacks();

    const std::shared_ptr<MicControls> mControls;
    const std::shared_ptr<CapturePath> mCapturePath;
    const MicStore mStore;

    std::mutex mLock;
    MicSettings mSettings GUARDED_BY(mLock);
    bool mApplyPending GUARDED_BY(mLock) = false;

    std::mutex mCallbacksLock;
    std::vector<std::shared_ptr<::aidl::vendor::nyquist::hardware::audio::mic::IMicCallback>>
            mCallbacks GUARDED_BY(mCallbacksLock);
    ndk::ScopedAIBinder_DeathRecipient mDeathRecipient;
};

}  // namespace aidl::android::hardware::audio::core::p30
