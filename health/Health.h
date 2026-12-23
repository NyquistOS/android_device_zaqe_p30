/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <health-impl/Health.h>

#include <memory>
#include <string_view>
#include <vector>

namespace aidl::android::hardware::health::p30 {

class Health : public ::aidl::android::hardware::health::Health {
  public:
    using ::aidl::android::hardware::health::Health::Health;

    ndk::ScopedAStatus getStorageInfo(std::vector<StorageInfo>* out) override;
    ndk::ScopedAStatus getDiskStats(std::vector<DiskStats>* out) override;
    ndk::ScopedAStatus getBatteryHealthData(BatteryHealthData* out) override;

  protected:
    void UpdateHealthInfo(HealthInfo* info) override;
};

}  // namespace aidl::android::hardware::health::p30
