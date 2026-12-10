/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <time.h>

#include <audio_utils/clock.h>

#include "RealTimePacer.h"

namespace aidl::android::hardware::audio::core::p30 {

int64_t monotonicNowNs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return audio_utils_ns_from_timespec(&ts);
}

void RealTimePacer::pace(size_t frameCount) {
    const int64_t now = monotonicNowNs();
    if (!mPacing) {
        mPacing = true;
        mStartNs = now;
        mFrames = 0;
    }
    mFrames += frameCount;
    // Keep the frame count below one second, so that the arithmetic below
    // cannot overflow however long the stream runs.
    if (const uint64_t seconds = mFrames / mSampleRate; seconds > 0) {
        mStartNs += static_cast<int64_t>(seconds) * NANOS_PER_SECOND;
        mFrames -= seconds * mSampleRate;
    }
    const int64_t due = mStartNs + static_cast<int64_t>(mFrames * NANOS_PER_SECOND /
                                                        static_cast<uint64_t>(mSampleRate));
    if (due > now) {
        const struct timespec ts = {.tv_sec = static_cast<time_t>(due / NANOS_PER_SECOND),
                                    .tv_nsec = static_cast<long>(due % NANOS_PER_SECOND)};
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
    } else if (now - due > static_cast<int64_t>(mBufferFrames) * NANOS_PER_SECOND /
                                   mSampleRate) {
        // The stream stalled for longer than a buffer: start over instead of
        // moving the backlog at once.
        mPacing = false;
    }
}

}  // namespace aidl::android::hardware::audio::core::p30
