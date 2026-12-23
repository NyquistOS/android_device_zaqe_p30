/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "power-p30"

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#include <string>

#include "CpuClamps.h"
#include "Power.h"

using aidl::android::hardware::power::impl::p30::Power;

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(0);

    p30::power::CpuClamps clamps("/dev/cpuctl");
    auto power = ndk::SharedRefBase::make<Power>(clamps);

    const std::string instance = std::string(Power::descriptor) + "/default";
    CHECK_EQ(AServiceManager_addService(power->asBinder().get(), instance.c_str()), STATUS_OK);

    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;  // Not reached
}
