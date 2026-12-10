/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstddef>
#include <cstdint>

namespace aidl::android::hardware::audio::core::p30 {

// CLOCK_MONOTONIC, in nanoseconds.
int64_t monotonicNowNs();

// Moves a stream's data in real time while it has no PCM (the device is
// gone, or another stream holds the front end): an output stream consumes
// what it is given, an input stream produces silence, at the stream's rate,
// as the PCM would. Worker thread only.
class RealTimePacer {
  public:
    RealTimePacer(int sampleRate, size_t bufferFrames)
        : mSampleRate(sampleRate), mBufferFrames(bufferFrames) {}

    // Returns once 'frameCount' more frames are due since pacing started.
    void pace(size_t frameCount);
    // Starts over at the next pace(): the stream stopped, or has a PCM.
    void reset() { mPacing = false; }

  private:
    const int mSampleRate;
    const size_t mBufferFrames;
    bool mPacing = false;
    int64_t mStartNs = 0;
    uint64_t mFrames = 0;
};

}  // namespace aidl::android::hardware::audio::core::p30
