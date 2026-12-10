/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

#include <android-base/thread_annotations.h>

#include "VolumeSchedule.h"

namespace aidl::android::hardware::audio::core::p30 {

// Applies hardware volume changes when they reach the DACs (see
// VolumeSchedule), from a thread of its own that sleeps until the next one
// is due. The thread starts with the first change that has to wait.
//
// The writer of the PCM reports its position after every write, and resets
// the schedule whenever the frames the PCM holds are dropped or the PCM is
// closed. Applications are serialised with reset(): once reset() returns, no
// change from before it will be applied any more.
//
// Lock order: the caller's locks, then mApplyLock, then mLock. 'apply' is
// called with mApplyLock held (and mLock not held), so it must not call back
// into this object.
class DeferredVolume {
  public:
    using Apply = std::function<void(const StereoVolume&)>;
    using Clock = std::function<int64_t()>;

    // 'clock' gives the time in the clock of the positions (CLOCK_MONOTONIC
    // nanoseconds by default); the thread sleeps on CLOCK_MONOTONIC.
    DeferredVolume(uint32_t sampleRate, Apply apply, Clock clock = monotonicNowNs);
    ~DeferredVolume();
    DeferredVolume(const DeferredVolume&) = delete;
    DeferredVolume& operator=(const DeferredVolume&) = delete;

    // Requests 'volume' from frame 'frame' on (see VolumeSchedule::request).
    // Applies it before returning if it is due already.
    void request(const StereoVolume& volume, uint64_t frame) EXCLUDES(mApplyLock, mLock);
    // See VolumeSchedule::setPosition. Never waits for an application.
    void setPosition(uint64_t written, const VolumeSchedule::Position& position) EXCLUDES(mLock);
    // Drops the queued changes; waits for an application in progress.
    void reset() EXCLUDES(mApplyLock, mLock);
    // Drops the queued changes and stops the thread. Nothing is applied
    // afterwards, not even by request().
    void stop() EXCLUDES(mApplyLock, mLock);

    static int64_t monotonicNowNs();

  private:
    void threadLoop();
    bool waitForDueChange() EXCLUDES(mLock);

    const Apply mApply;
    const Clock mClock;
    std::mutex mApplyLock;
    std::mutex mLock ACQUIRED_AFTER(mApplyLock);
    std::condition_variable mWakeUp;
    VolumeSchedule mSchedule GUARDED_BY(mLock);
    bool mStopped GUARDED_BY(mLock) = false;
    std::thread mThread GUARDED_BY(mLock);
};

}  // namespace aidl::android::hardware::audio::core::p30
