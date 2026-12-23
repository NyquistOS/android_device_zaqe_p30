/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <android-base/logging.h>
#include <health-impl/HalHealthLoop.h>
#include <health/utils.h>

#include <memory>
#include <string_view>

#include "Health.h"

#ifndef CHARGER_FORCE_NO_UI
#define CHARGER_FORCE_NO_UI 0
#endif

#if !CHARGER_FORCE_NO_UI
#include <health-impl/ChargerUtils.h>
#endif

using aidl::android::hardware::health::HalHealthLoop;
using aidl::android::hardware::health::p30::Health;

int main(int argc, char** argv) {
#ifdef __ANDROID_RECOVERY__
    android::base::InitLogging(argv, android::base::KernelLogger);
#endif

    auto config = std::make_unique<healthd_config>();
    android::hardware::health::InitHealthdConfig(config.get());
    auto health = ndk::SharedRefBase::make<Health>("default", std::move(config));

    if (argc >= 2 && std::string_view(argv[1]) == "--charger") {
#if !CHARGER_FORCE_NO_UI
        using aidl::android::hardware::health::charger::ChargerCallback;
        using aidl::android::hardware::health::charger::ChargerModeMain;

        return ChargerModeMain(health, std::make_shared<ChargerCallback>(health));
#endif
    }

    return std::make_shared<HalHealthLoop>(health, health)->StartLoop();
}
