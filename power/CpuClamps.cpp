/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "power-p30"

#include "CpuClamps.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/unique_fd.h>
#include <fcntl.h>

#include <algorithm>
#include <utility>

namespace p30::power {

using android::base::unique_fd;
using namespace std::chrono_literals;

namespace {

/*
 * In percent of the capacity of the fastest CPU. A touch has to bring the CPUs
 * well above their lowest frequency, which is 45 % of the highest one on the
 * fast cluster, before the first frame that answers it. 80 gains nothing over
 * 60.
 */
constexpr int kInteractionMin = 60;
constexpr int kLaunchMin = 80;
constexpr int kLowPowerMax = 50;

/* The framework ends a launch, unless it gets lost on the way */
constexpr auto kLaunchLimit = 5s;
constexpr auto kInteractionLimit = 5s;

constexpr const char* kTopApp = "top-app";
constexpr const char* kCappedGroups[] = {"top-app", "foreground_window", "background",
                                         "system-background"};

}  // namespace

CpuClamps::CpuClamps(std::string root) : mRoot(std::move(root)) {
    {
        std::lock_guard lock(mLock);
        apply();
    }
    mThread = std::thread([this] { run(); });
}

CpuClamps::~CpuClamps() {
    {
        std::lock_guard lock(mLock);
        mExit = true;
    }
    mChanged.notify_one();
    mThread.join();
}

void CpuClamps::interaction(std::chrono::milliseconds duration) {
    const auto end = Clock::now() + std::clamp<std::chrono::milliseconds>(duration, 0ms,
                                                                          kInteractionLimit);
    std::lock_guard lock(mLock);
    mInteractionEnd = std::max(mInteractionEnd, end);
    apply();
    mChanged.notify_one();
}

void CpuClamps::setLaunching(bool launching) {
    std::lock_guard lock(mLock);
    mLaunchEnd = launching ? Clock::now() + kLaunchLimit : Clock::time_point{};
    apply();
    mChanged.notify_one();
}

void CpuClamps::setLowPower(bool lowPower) {
    std::lock_guard lock(mLock);
    mLowPower = lowPower;
    apply();
}

void CpuClamps::apply() {
    const auto now = Clock::now();
    int min = 0;

    if (mLaunchEnd > now) {
        min = kLaunchMin;
    } else if (mInteractionEnd > now) {
        min = kInteractionMin;
    }

    const int max = mLowPower ? kLowPowerMax : 100;
    min = std::min(min, max);

    if (max != mAppsMax) {
        for (const char* group : kCappedGroups) {
            write(group, "cpu.uclamp.max", max == 100 ? "max" : std::to_string(max));
        }
        mAppsMax = max;
    }
    if (min != mTopAppMin) {
        write(kTopApp, "cpu.uclamp.min", std::to_string(min));
        mTopAppMin = min;
    }
}

void CpuClamps::write(const std::string& group, const char* clamp, const std::string& value) const {
    const std::string path = mRoot + "/" + group + "/" + clamp;

    /* Without O_CREAT, which root may not use in these directories of system */
    const unique_fd fd(open(path.c_str(), O_WRONLY | O_TRUNC | O_CLOEXEC));
    if (fd < 0 || !android::base::WriteStringToFd(value, fd)) {
        PLOG(ERROR) << "Failed to write " << value << " to " << path;
    }
}

/* Ends the boosts. Without one, it sleeps until the next. */
void CpuClamps::run() {
    std::unique_lock lock(mLock);
    android::base::ScopedLockAssertion assumeLocked(mLock);

    while (!mExit) {
        const auto now = Clock::now();
        auto next = Clock::time_point::max();

        for (const auto end : {mLaunchEnd, mInteractionEnd}) {
            if (end > now) next = std::min(next, end);
        }

        if (next == Clock::time_point::max()) {
            mChanged.wait(lock);
        } else {
            mChanged.wait_until(lock, next);
        }
        apply();
    }
}

}  // namespace p30::power
