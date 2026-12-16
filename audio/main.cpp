/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_Main"

#include <cstdlib>
#include <ctime>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <system/audio_config.h>

#include "CapturePath.h"
#include "DacPath.h"
#include "DacService.h"
#include "MicService.h"
#include "ModuleP30.h"
#include "PowerDownDelay.h"
#include "SoundCard.h"
#include "TinyAlsaCardMixer.h"
#include "core-impl/AudioPolicyConfigXmlConverter.h"
#include "core-impl/ChildInterface.h"
#include "core-impl/Config.h"

using aidl::android::hardware::audio::core::ChildInterface;
using aidl::android::hardware::audio::core::Config;
using aidl::android::hardware::audio::core::Module;
using aidl::android::hardware::audio::core::internal::AudioPolicyConfigXmlConverter;
using aidl::android::hardware::audio::core::p30::CapturePath;
using aidl::android::hardware::audio::core::p30::DacPath;
using aidl::android::hardware::audio::core::p30::DacService;
using aidl::android::hardware::audio::core::p30::DacStore;
using aidl::android::hardware::audio::core::p30::findSoundCard;
using aidl::android::hardware::audio::core::p30::findSoundPcm;
using aidl::android::hardware::audio::core::p30::MicControls;
using aidl::android::hardware::audio::core::p30::MicService;
using aidl::android::hardware::audio::core::p30::MicStore;
using aidl::android::hardware::audio::core::p30::ModuleP30;
using aidl::android::hardware::audio::core::p30::SoundCardLayout;
using aidl::android::hardware::audio::core::p30::SysfsPowerDownDelay;
using aidl::android::hardware::audio::core::p30::TinyAlsaCardMixer;

namespace {

// Where DacService keeps the user's DAC settings and presets; the
// directory is made by init.mt6765.rc.
constexpr char kDacStorePath[] = "/data/vendor/audio_dac/dac.json";
// Where MicService keeps the user's microphone settings.
constexpr char kMicStorePath[] = "/data/vendor/audio_mic/mic.json";

template <typename Service>
void addService(const std::shared_ptr<Service>& service) {
    const std::string fqn = std::string(Service::descriptor).append("/default");
    if (AServiceManager_addService(service->asBinder().get(), fqn.c_str()) != STATUS_OK) {
        LOG(ERROR) << "failed to register \"" << fqn << "\"";
    }
}

// The "default" (primary) module is the DAC path; usb, r_submix and
// bluetooth use the AOSP implementations as they are.
std::shared_ptr<Module> createModuleInstance(Module::Type type,
                                             std::unique_ptr<Module::Configuration>&& config,
                                             const std::shared_ptr<DacPath>& dacPath,
                                             const std::shared_ptr<CapturePath>& capturePath) {
    if (type == Module::Type::DEFAULT) {
        return ndk::SharedRefBase::make<ModuleP30>(std::move(config), dacPath, capturePath);
    }
    return Module::createInstance(type, std::move(config));
}

ChildInterface<Module> createModule(const std::string& name,
                                    std::unique_ptr<Module::Configuration>&& config,
                                    const std::shared_ptr<DacPath>& dacPath,
                                    const std::shared_ptr<CapturePath>& capturePath) {
    auto type = Module::typeFromString(name);
    if (!type.has_value()) {
        LOG(ERROR) << __func__ << ": module type \"" << name << "\" is not supported";
        return {};
    }
    auto module = createModuleInstance(*type, std::move(config), dacPath, capturePath);
    if (module == nullptr) return {};
    ChildInterface<Module> result;
    result = std::move(module);
    const std::string fqn = std::string(Module::descriptor).append("/").append(name);
    if (AServiceManager_addService(result.getBinder(), fqn.c_str()) != STATUS_OK) {
        LOG(ERROR) << __func__ << ": failed to register \"" << fqn << "\"";
        return {};
    }
    return result;
}

}  // namespace

int main() {
    // The AOSP module implementations use random values internally.
    std::srand(std::time(nullptr));

    android::base::SetMinimumLogSeverity(android::base::INFO);
    ABinderProcess_setThreadPoolMaxThreadCount(16);
    ABinderProcess_startThreadPool();

    AudioPolicyConfigXmlConverter audioPolicyConverter{
            ::android::audio_get_audio_policy_config_file()};

    auto config = ndk::SharedRefBase::make<Config>(audioPolicyConverter);
    const std::string configFqn = std::string(Config::descriptor).append("/default");
    if (AServiceManager_addService(config->asBinder().get(), configFqn.c_str()) != STATUS_OK) {
        LOG(ERROR) << "failed to register \"" << configFqn << "\"";
    }

    // The DACs: their path, which the primary module's streams share, and
    // the user's settings of them, applied before any stream can start.
    auto dacPath = std::make_shared<DacPath>();
    auto dac = ndk::SharedRefBase::make<DacService>(
            std::make_shared<TinyAlsaCardMixer>(dacPath->getDeviceProfile().card),
            std::make_shared<SysfsPowerDownDelay>(findSoundCard().layout->dacPowerDownDelayFiles),
            DacStore(kDacStorePath),
            [dacPath](const std::function<void()>& change) { dacPath->reconfigure(change); });
    dac->start();
    addService(dac);

    // The uplink: its path, which the primary module's input streams share,
    // and the user's settings of the microphones, applied before any
    // stream can start.
    const int card = dacPath->getDeviceProfile().card;
    const SoundCardLayout& layout = *findSoundCard().layout;
    auto micControls =
            std::make_shared<MicControls>(std::make_shared<TinyAlsaCardMixer>(card), *layout.mic);
    auto capturePath = std::make_shared<CapturePath>(
            micControls, card,
            findSoundPcm(card, layout.captureStream, true /*capture*/,
                         layout.captureFallbackDevice));
    auto mic = ndk::SharedRefBase::make<MicService>(micControls, capturePath,
                                                    MicStore(kMicStorePath));
    mic->start();
    addService(mic);

    std::vector<ChildInterface<Module>> modules;
    auto moduleConfigs(audioPolicyConverter.releaseModuleConfigs());
    for (auto& [name, moduleConfig] : *moduleConfigs) {
        if (auto module = createModule(name, std::move(moduleConfig), dacPath, capturePath);
            module) {
            modules.push_back(std::move(module));
        }
    }

    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;  // should not reach
}
