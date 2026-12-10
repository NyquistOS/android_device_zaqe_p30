/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <algorithm>

#include "VolumeSchedule.h"

namespace aidl::android::hardware::audio::core::p30 {

namespace {

constexpr uint64_t kNanosPerSecond = 1'000'000'000;

// Whole frames played in 'ns' (rounded down). Split into seconds and the
// rest, so that no intermediate value can overflow.
uint64_t framesIn(uint64_t ns, uint32_t sampleRate) {
    return ns / kNanosPerSecond * sampleRate + ns % kNanosPerSecond * sampleRate / kNanosPerSecond;
}

// Time 'frames' take to play (rounded up), so that framesIn() of it gives at
// least 'frames' back.
uint64_t nsFor(uint64_t frames, uint32_t sampleRate) {
    return frames / sampleRate * kNanosPerSecond +
           (frames % sampleRate * kNanosPerSecond + sampleRate - 1) / sampleRate;
}

}  // namespace

VolumeSchedule::VolumeSchedule(uint32_t sampleRate) : mSampleRate(std::max(sampleRate, 1u)) {}

void VolumeSchedule::reset() {
    mWritten = 0;
    mPosition = {};
    mQueue.clear();
}

void VolumeSchedule::setPosition(uint64_t written, const Position& position) {
    mWritten = written;
    mPosition = position;
}

uint64_t VolumeSchedule::presentedAt(int64_t nowNs) const {
    const uint64_t presented = std::min(mPosition.presented, mWritten);
    if (!mPosition.running || nowNs <= mPosition.timeNs) return presented;
    const uint64_t played = framesIn(static_cast<uint64_t>(nowNs - mPosition.timeNs), mSampleRate);
    // The PCM cannot play what was not written: it underruns.
    return played >= mWritten - presented ? mWritten : presented + played;
}

bool VolumeSchedule::request(const StereoVolume& volume, uint64_t frame, int64_t nowNs) {
    if (frame <= presentedAt(nowNs)) {
        mQueue.clear();
        return true;
    }
    // Requests come in order, so their frames do not decrease. A change
    // queued for the same frame (or a later one, which cannot happen unless
    // the PCM was reopened without a reset) is superseded.
    while (!mQueue.empty() && mQueue.back().frame >= frame) mQueue.pop_back();
    mQueue.push_back({volume, frame});
    return false;
}

std::optional<StereoVolume> VolumeSchedule::takeDue(int64_t nowNs) {
    const uint64_t presented = presentedAt(nowNs);
    std::optional<StereoVolume> due;
    while (!mQueue.empty() && mQueue.front().frame <= presented) {
        due = mQueue.front().volume;
        mQueue.pop_front();
    }
    return due;
}

std::optional<int64_t> VolumeSchedule::nextDueNs() const {
    if (mQueue.empty()) return std::nullopt;
    const uint64_t frame = mQueue.front().frame;
    const uint64_t presented = std::min(mPosition.presented, mWritten);
    if (frame <= presented) return mPosition.timeNs;
    // Not before the PCM runs, nor before the frame is written.
    if (!mPosition.running || frame > mWritten) return std::nullopt;
    return mPosition.timeNs + static_cast<int64_t>(nsFor(frame - presented, mSampleRate));
}

}  // namespace aidl::android::hardware::audio::core::p30
