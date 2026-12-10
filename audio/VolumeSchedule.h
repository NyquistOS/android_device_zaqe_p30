/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstdint>
#include <deque>
#include <optional>

namespace aidl::android::hardware::audio::core::p30 {

// A hardware volume for the two DACs, as linear amplitudes.
struct StereoVolume {
    float left = 1.0f;
    float right = 1.0f;

    bool operator==(const StereoVolume&) const = default;
};

// When hardware volume changes reach the DACs.
//
// A volume set on a stream applies from the first frame written after it:
// frames written before were produced for the previous volume (the framework
// switches between hardware and software volume at buffer boundaries). Those
// frames may still be queued in the PCM, so the change is held back until
// they have played, that is until the first frame written after the change
// reaches the DAC. Changes are kept in the order they were made; when several
// are due, only the latest matters.
//
// The position of the PCM is fed in by the writer: how many frames were
// written since the PCM was opened, and how many of them had left the buffer
// at some time. While the PCM runs, the position advances at the sample rate
// from there (and never beyond what was written); while it does not run (not
// started yet, or stopped by an underrun), it stays where it is.
//
// Times are in nanoseconds of CLOCK_MONOTONIC, the clock of the PCM's
// timestamps. Not thread-safe.
class VolumeSchedule {
  public:
    struct Position {
        // Frames of the PCM that had been played at 'timeNs'.
        uint64_t presented = 0;
        int64_t timeNs = 0;
        // Whether the PCM was running then.
        bool running = false;
    };

    explicit VolumeSchedule(uint32_t sampleRate);

    // Drops every queued change and forgets the position: the PCM is
    // closed (or the frames it holds are being dropped), or not open yet.
    void reset();

    // 'written' frames have been written since the PCM was opened.
    void setPosition(uint64_t written, const Position& position);

    // Requests 'volume' from frame 'frame' on, counting the frames written
    // since the PCM was opened (that is, the frames written before the
    // request). Returns true if that frame is due already (everything
    // before it has been played, or nothing was written): the caller applies
    // the volume right away, and every queued change is dropped as
    // superseded. Otherwise the change is queued.
    bool request(const StereoVolume& volume, uint64_t frame, int64_t nowNs);

    // Removes the changes due at 'nowNs', and returns the latest of them.
    std::optional<StereoVolume> takeDue(int64_t nowNs);

    // When the first queued change is due. Unset when nothing is queued, or
    // while the PCM does not run: the time is known once it runs again.
    std::optional<int64_t> nextDueNs() const;

    // Frames played at 'nowNs', as far as the position tells.
    uint64_t presentedAt(int64_t nowNs) const;

    bool empty() const { return mQueue.empty(); }
    size_t size() const { return mQueue.size(); }

  private:
    struct Change {
        StereoVolume volume;
        uint64_t frame;
    };

    const uint32_t mSampleRate;
    uint64_t mWritten = 0;
    Position mPosition;
    std::deque<Change> mQueue;
};

}  // namespace aidl::android::hardware::audio::core::p30
