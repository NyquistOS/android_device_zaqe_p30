/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "Health.h"

#include <android-base/file.h>
#include <android-base/logging.h>

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <string>
#include <utility>

namespace aidl::android::hardware::health::p30 {

using ::android::base::ReadFileToString;
using ndk::ScopedAStatus;

namespace {

constexpr const char* kLifeTime = "/sys/block/mmcblk0/device/life_time";
constexpr const char* kPreEolInfo = "/sys/block/mmcblk0/device/pre_eol_info";
constexpr const char* kRevision = "/sys/block/mmcblk0/device/rev";
constexpr const char* kStat = "/sys/block/mmcblk0/stat";

ScopedAStatus readError(const char* path) {
    LOG(ERROR) << "Failed to read " << path;
    return ScopedAStatus::fromServiceSpecificErrorWithMessage(IHealth::STATUS_UNKNOWN, path);
}

/*
 * In percent of a new battery. The fuel gauge learns the capacity of the
 * battery. Until it has, it gives that of a new one.
 */
int64_t stateOfHealth(int64_t fullUah, int64_t designUah) {
    if (fullUah <= 0 || designUah <= 0) return 0;

    return std::min<int64_t>((fullUah * 100 + designUah / 2) / designUah, 100);
}

}  // namespace

ScopedAStatus Health::getStorageInfo(std::vector<StorageInfo>* out) {
    StorageInfo info;
    std::string text;

    out->clear();

    /* All of them are hexadecimal, as in the extended CSD register */
    if (!ReadFileToString(kLifeTime, &text) ||
        sscanf(text.c_str(), "%x %x", &info.lifetimeA, &info.lifetimeB) != 2) {
        return readError(kLifeTime);
    }
    if (!ReadFileToString(kPreEolInfo, &text) || sscanf(text.c_str(), "%x", &info.eol) != 1) {
        return readError(kPreEolInfo);
    }

    int revision;
    if (!ReadFileToString(kRevision, &text) || sscanf(text.c_str(), "%x", &revision) != 1) {
        return readError(kRevision);
    }
    /* EXT_CSD_REV 7 is JEDEC eMMC 5.0, and 8 is 5.1 */
    info.version = revision == 8 ? "emmc 5.1" : revision == 7 ? "emmc 5.0" : "emmc";

    out->push_back(std::move(info));
    return ScopedAStatus::ok();
}

ScopedAStatus Health::getDiskStats(std::vector<DiskStats>* out) {
    DiskStats stats;
    std::string text;

    out->clear();

    if (!ReadFileToString(kStat, &text) ||
        sscanf(text.c_str(),
               "%" SCNd64 " %" SCNd64 " %" SCNd64 " %" SCNd64 " %" SCNd64 " %" SCNd64 " %" SCNd64
               " %" SCNd64 " %" SCNd64 " %" SCNd64 " %" SCNd64,
               &stats.reads, &stats.readMerges, &stats.readSectors, &stats.readTicks, &stats.writes,
               &stats.writeMerges, &stats.writeSectors, &stats.writeTicks, &stats.ioInFlight,
               &stats.ioTicks, &stats.ioInQueue) != 11) {
        return readError(kStat);
    }

    out->push_back(stats);
    return ScopedAStatus::ok();
}

ScopedAStatus Health::getBatteryHealthData(BatteryHealthData* out) {
    auto status = ::aidl::android::hardware::health::Health::getBatteryHealthData(out);

    if (status.isOk()) {
        out->batteryStateOfHealth =
                stateOfHealth(getFullChargeUah(), getFullChargeDesignCapacityUah());
    }
    return status;
}

void Health::UpdateHealthInfo(HealthInfo* info) {
    if (!info->batteryHealthData.has_value()) info->batteryHealthData.emplace();

    info->batteryHealthData->batteryStateOfHealth =
            stateOfHealth(info->batteryFullChargeUah, info->batteryFullChargeDesignCapacityUah);
}

}  // namespace aidl::android::hardware::health::p30
