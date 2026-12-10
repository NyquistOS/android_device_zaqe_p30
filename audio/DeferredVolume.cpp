/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <pthread.h>
#include <sys/resource.h>
#include <time.h>

#include <chrono>
#include <optional>
#include <utility>

#include <system/thread_defs.h>

#include "DeferredVolume.h"

namespace aidl::android::hardware::audio::core::p30 {

DeferredVolume::DeferredVolume(uint32_t sampleRate, Apply apply, Clock clock)
    : mApply(std::move(apply)), mClock(std::move(clock)), mSchedule(sampleRate) {}

DeferredVolume::~DeferredVolume() {
    stop();
}

int64_t DeferredVolume::monotonicNowNs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

void DeferredVolume::request(const StereoVolume& volume, uint64_t frame) {
    std::lock_guard applyGuard(mApplyLock);
    {
        std::lock_guard guard(mLock);
        if (mStopped) return;
        if (!mSchedule.request(volume, frame, mClock())) {
            if (!mThread.joinable()) mThread = std::thread(&DeferredVolume::threadLoop, this);
            mWakeUp.notify_one();
            return;
        }
    }
    mApply(volume);
}

void DeferredVolume::setPosition(uint64_t written, const VolumeSchedule::Position& position) {
    std::lock_guard guard(mLock);
    mSchedule.setPosition(written, position);
    if (!mSchedule.empty()) mWakeUp.notify_one();
}

void DeferredVolume::reset() {
    std::lock_guard applyGuard(mApplyLock);
    std::lock_guard guard(mLock);
    mSchedule.reset();
}

void DeferredVolume::stop() {
    std::thread thread;
    {
        std::lock_guard applyGuard(mApplyLock);
        std::lock_guard guard(mLock);
        mStopped = true;
        mSchedule.reset();
        thread = std::move(mThread);
        mWakeUp.notify_one();
    }
    if (thread.joinable()) thread.join();
}

bool DeferredVolume::waitForDueChange() {
    std::unique_lock lock(mLock);
    ::android::base::ScopedLockAssertion lockAssertion(mLock);
    while (!mStopped) {
        const std::optional<int64_t> dueNs = mSchedule.nextDueNs();
        if (!dueNs.has_value()) {
            // Nothing queued, or the PCM does not run: wait for news.
            mWakeUp.wait(lock);
            continue;
        }
        const int64_t nowNs = mClock();
        if (*dueNs <= nowNs) return true;
        mWakeUp.wait_for(lock, std::chrono::nanoseconds(*dueNs - nowNs));
    }
    return false;
}

void DeferredVolume::threadLoop() {
    pthread_setname_np(pthread_self(), "p30_hw_volume");
    // Volume changes are timed to the audio: keep up with the audio threads.
    // Without the privilege for it, the thread keeps its default priority.
    setpriority(PRIO_PROCESS, 0, ANDROID_PRIORITY_URGENT_AUDIO);
    while (waitForDueChange()) {
        std::lock_guard applyGuard(mApplyLock);
        std::optional<StereoVolume> due;
        {
            std::lock_guard guard(mLock);
            if (mStopped) return;
            // A reset() since the wait may have dropped the change.
            due = mSchedule.takeDue(mClock());
        }
        if (due.has_value()) mApply(*due);
    }
}

}  // namespace aidl::android::hardware::audio::core::p30
