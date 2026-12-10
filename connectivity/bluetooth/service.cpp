/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "android.hardware.bluetooth-service.p30"

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#include "BluetoothHci.h"

using aidl::android::hardware::bluetooth::p30::BluetoothHci;

int main(int /* argc */, char** argv) {
    android::base::InitLogging(argv, android::base::LogdLogger(android::base::SYSTEM));

    // One client at a time: all binder calls are served on the main thread.
    ABinderProcess_setThreadPoolMaxThreadCount(0);

    auto hci = ndk::SharedRefBase::make<BluetoothHci>();
    const std::string instance = std::string(BluetoothHci::descriptor) + "/default";
    if (AServiceManager_addService(hci->asBinder().get(), instance.c_str()) != STATUS_OK) {
        LOG(ERROR) << "Unable to register " << instance;
        return 1;
    }

    ABinderProcess_joinThreadPool();
    return 1;  // should not be reached
}
