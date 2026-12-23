/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <android-base/thread_annotations.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace p30::power {

/*
 * The CPU utilization clamps of the app cgroups. schedutil picks the CPU
 * frequency from the clamped utilization: a minimum makes the CPUs of the app
 * on top start fast, a maximum keeps apps from the highest frequencies, which
 * need the highest voltages.
 *
 * Only the groups of apps on the screen and in the background are capped:
 * playback in the foreground or system groups never is.
 */
class CpuClamps {
  public:
    using Clock = std::chrono::steady_clock;

    explicit CpuClamps(std::string root);
    ~CpuClamps();

    CpuClamps(const CpuClamps&) = delete;
    CpuClamps& operator=(const CpuClamps&) = delete;

    /* Boost the app on top for a touch. Longer boosts are never cut short. */
    void interaction(std::chrono::milliseconds duration);
    /* Boost the app on top while it launches, with a limit. */
    void setLaunching(bool launching);
    void setLowPower(bool lowPower);

  private:
    void run();
    void apply() REQUIRES(mLock);
    void write(const std::string& group, const char* clamp, const std::string& value) const;

    const std::string mRoot;

    std::mutex mLock;
    std::condition_variable mChanged;
    Clock::time_point mInteractionEnd GUARDED_BY(mLock);
    Clock::time_point mLaunchEnd GUARDED_BY(mLock);
    bool mLowPower GUARDED_BY(mLock) = false;
    bool mExit GUARDED_BY(mLock) = false;

    /* What the clamps were last set to, in %. Unknown at first. */
    int mTopAppMin GUARDED_BY(mLock) = -1;
    int mAppsMax GUARDED_BY(mLock) = -1;

    std::thread mThread;
};

}  // namespace p30::power
