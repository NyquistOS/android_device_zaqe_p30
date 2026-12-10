/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_Main"

#include <cstdlib>
#include <ctime>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <system/audio_config.h>

#include "ModuleP30.h"
#include "core-impl/AudioPolicyConfigXmlConverter.h"
#include "core-impl/ChildInterface.h"
#include "core-impl/Config.h"

using aidl::android::hardware::audio::core::ChildInterface;
using aidl::android::hardware::audio::core::Config;
using aidl::android::hardware::audio::core::Module;
using aidl::android::hardware::audio::core::internal::AudioPolicyConfigXmlConverter;
using aidl::android::hardware::audio::core::p30::ModuleP30;

namespace {

// The "default" (primary) module is the DAC path; usb, r_submix and
// bluetooth use the AOSP implementations as they are.
std::shared_ptr<Module> createModuleInstance(Module::Type type,
                                             std::unique_ptr<Module::Configuration>&& config) {
    if (type == Module::Type::DEFAULT) {
        return ndk::SharedRefBase::make<ModuleP30>(std::move(config));
    }
    return Module::createInstance(type, std::move(config));
}

ChildInterface<Module> createModule(const std::string& name,
                                    std::unique_ptr<Module::Configuration>&& config) {
    auto type = Module::typeFromString(name);
    if (!type.has_value()) {
        LOG(ERROR) << __func__ << ": module type \"" << name << "\" is not supported";
        return {};
    }
    auto module = createModuleInstance(*type, std::move(config));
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

    std::vector<ChildInterface<Module>> modules;
    auto moduleConfigs(audioPolicyConverter.releaseModuleConfigs());
    for (auto& [name, moduleConfig] : *moduleConfigs) {
        if (auto module = createModule(name, std::move(moduleConfig)); module) {
            modules.push_back(std::move(module));
        }
    }

    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;  // should not reach
}
