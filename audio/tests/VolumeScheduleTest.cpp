/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cstdint>
#include <limits>
#include <optional>

#include <gtest/gtest.h>

#include "VolumeSchedule.h"

namespace aidl::android::hardware::audio::core::p30 {
namespace {

constexpr uint32_t kRate = 48000;
constexpr int64_t kMs = 1'000'000;
constexpr int64_t kSecond = 1000 * kMs;
// An arbitrary origin, to keep the arithmetic away from zero.
constexpr int64_t kT0 = 1000 * kSecond;

constexpr StereoVolume kQuiet{0.5f, 0.5f};
constexpr StereoVolume kLoud{1.0f, 1.0f};
constexpr StereoVolume kMute{0.0f, 0.0f};
constexpr StereoVolume kLeftOnly{1.0f, 0.0f};

VolumeSchedule::Position running(uint64_t presented, int64_t timeNs) {
    return {.presented = presented, .timeNs = timeNs, .running = true};
}

VolumeSchedule::Position stopped(uint64_t presented) {
    return {.presented = presented, .timeNs = kT0, .running = false};
}

TEST(VolumeScheduleTest, NothingWrittenIsDueAtOnce) {
    VolumeSchedule schedule(kRate);
    EXPECT_TRUE(schedule.request(kQuiet, 0, kT0));
    EXPECT_TRUE(schedule.empty());
    EXPECT_EQ(schedule.nextDueNs(), std::nullopt);
}

TEST(VolumeScheduleTest, EverythingPlayedIsDueAtOnce) {
    VolumeSchedule schedule(kRate);
    // 4800 frames written, the PCM has played them all by now (underrun).
    schedule.setPosition(4800, running(0, kT0));
    EXPECT_TRUE(schedule.request(kQuiet, 4800, kT0 + 100 * kMs));
    EXPECT_TRUE(schedule.request(kLoud, 4800, kT0 + 200 * kMs));
    EXPECT_TRUE(schedule.empty());
}

TEST(VolumeScheduleTest, WaitsForTheQueuedFrames) {
    VolumeSchedule schedule(kRate);
    // 4800 frames written, 2400 of them played at kT0: 2400 frames (50 ms)
    // queued.
    schedule.setPosition(4800, running(2400, kT0));
    EXPECT_FALSE(schedule.request(kQuiet, 4800, kT0));
    ASSERT_EQ(schedule.nextDueNs(), kT0 + 50 * kMs);
    EXPECT_EQ(schedule.takeDue(kT0 + 50 * kMs - 1), std::nullopt);
    EXPECT_EQ(schedule.takeDue(kT0 + 50 * kMs), kQuiet);
    EXPECT_TRUE(schedule.empty());
    EXPECT_EQ(schedule.nextDueNs(), std::nullopt);
}

TEST(VolumeScheduleTest, DueTimeRoundsUp) {
    VolumeSchedule schedule(44100);
    schedule.setPosition(1, running(0, kT0));
    EXPECT_FALSE(schedule.request(kQuiet, 1, kT0));
    // One frame at 44.1 kHz is 22675.7 ns.
    ASSERT_EQ(schedule.nextDueNs(), kT0 + 22676);
    EXPECT_EQ(schedule.presentedAt(kT0 + 22675), 0u);
    EXPECT_EQ(schedule.presentedAt(kT0 + 22676), 1u);
    EXPECT_EQ(schedule.takeDue(kT0 + 22675), std::nullopt);
    EXPECT_EQ(schedule.takeDue(kT0 + 22676), kQuiet);
}

TEST(VolumeScheduleTest, ChangesApplyInOrder) {
    VolumeSchedule schedule(kRate);
    schedule.setPosition(480, running(0, kT0));
    EXPECT_FALSE(schedule.request(kQuiet, 480, kT0));
    schedule.setPosition(960, running(0, kT0));
    EXPECT_FALSE(schedule.request(kMute, 960, kT0));
    schedule.setPosition(1440, running(0, kT0));
    EXPECT_FALSE(schedule.request(kLoud, 1440, kT0));
    EXPECT_EQ(schedule.size(), 3u);

    EXPECT_EQ(schedule.nextDueNs(), kT0 + 10 * kMs);
    EXPECT_EQ(schedule.takeDue(kT0 + 10 * kMs), kQuiet);
    EXPECT_EQ(schedule.nextDueNs(), kT0 + 20 * kMs);
    EXPECT_EQ(schedule.takeDue(kT0 + 20 * kMs), kMute);
    EXPECT_EQ(schedule.nextDueNs(), kT0 + 30 * kMs);
    EXPECT_EQ(schedule.takeDue(kT0 + 30 * kMs), kLoud);
    EXPECT_TRUE(schedule.empty());
}

TEST(VolumeScheduleTest, OnlyTheLatestDueChangeMatters) {
    VolumeSchedule schedule(kRate);
    schedule.setPosition(480, running(0, kT0));
    EXPECT_FALSE(schedule.request(kQuiet, 480, kT0));
    schedule.setPosition(960, running(0, kT0));
    EXPECT_FALSE(schedule.request(kMute, 960, kT0));
    schedule.setPosition(1440, running(0, kT0));
    EXPECT_FALSE(schedule.request(kLoud, 1440, kT0));
    // Late (the thread was held up): the first two are due together.
    EXPECT_EQ(schedule.takeDue(kT0 + 25 * kMs), kMute);
    EXPECT_EQ(schedule.size(), 1u);
    EXPECT_EQ(schedule.takeDue(kT0 + 40 * kMs), kLoud);
}

TEST(VolumeScheduleTest, SameFrameSupersedes) {
    VolumeSchedule schedule(kRate);
    schedule.setPosition(480, running(0, kT0));
    EXPECT_FALSE(schedule.request(kQuiet, 480, kT0));
    EXPECT_FALSE(schedule.request(kLeftOnly, 480, kT0));
    EXPECT_EQ(schedule.size(), 1u);
    EXPECT_EQ(schedule.takeDue(kT0 + 10 * kMs), kLeftOnly);
}

TEST(VolumeScheduleTest, DueRequestSupersedesQueuedOnes) {
    VolumeSchedule schedule(kRate);
    schedule.setPosition(480, running(0, kT0));
    EXPECT_FALSE(schedule.request(kQuiet, 480, kT0));
    // Later, everything has played (the writer stalled): the next change is
    // due at once, and the queued one would only undo it.
    EXPECT_TRUE(schedule.request(kLoud, 480, kT0 + 50 * kMs));
    EXPECT_TRUE(schedule.empty());
    EXPECT_EQ(schedule.takeDue(kT0 + 100 * kMs), std::nullopt);
}

TEST(VolumeScheduleTest, WaitsForThePcmToStart) {
    VolumeSchedule schedule(kRate);
    // Below the start threshold, nothing plays yet.
    schedule.setPosition(1024, stopped(0));
    EXPECT_FALSE(schedule.request(kQuiet, 1024, kT0));
    EXPECT_EQ(schedule.nextDueNs(), std::nullopt);
    EXPECT_EQ(schedule.takeDue(kT0 + kSecond), std::nullopt);
    // It starts: the change is due once the 1024 frames before it played.
    schedule.setPosition(2048, running(0, kT0 + kSecond));
    ASSERT_TRUE(schedule.nextDueNs().has_value());
    EXPECT_EQ(*schedule.nextDueNs(), kT0 + kSecond + (1024 * kSecond + kRate - 1) / kRate);
    EXPECT_EQ(schedule.takeDue(*schedule.nextDueNs()), kQuiet);
}

TEST(VolumeScheduleTest, NoTimeUntilTheFrameIsWritten) {
    VolumeSchedule schedule(kRate);
    // Should a request name a frame not written yet, it waits for it.
    schedule.setPosition(480, running(0, kT0));
    EXPECT_FALSE(schedule.request(kQuiet, 960, kT0));
    EXPECT_EQ(schedule.nextDueNs(), std::nullopt);
    EXPECT_EQ(schedule.takeDue(kT0 + kSecond), std::nullopt);
    schedule.setPosition(1440, running(480, kT0 + kSecond));
    EXPECT_EQ(schedule.nextDueNs(), kT0 + kSecond + 10 * kMs);
}

TEST(VolumeScheduleTest, NeverPlaysBeyondWhatWasWritten) {
    VolumeSchedule schedule(kRate);
    schedule.setPosition(480, running(0, kT0));
    EXPECT_EQ(schedule.presentedAt(kT0 - kSecond), 0u);
    EXPECT_EQ(schedule.presentedAt(kT0), 0u);
    EXPECT_EQ(schedule.presentedAt(kT0 + 5 * kMs), 240u);
    EXPECT_EQ(schedule.presentedAt(kT0 + 10 * kMs), 480u);
    EXPECT_EQ(schedule.presentedAt(kT0 + kSecond), 480u);
    // An inconsistent position (more played than written) is clamped.
    schedule.setPosition(480, running(960, kT0));
    EXPECT_EQ(schedule.presentedAt(kT0), 480u);
}

TEST(VolumeScheduleTest, UnderrunRecovery) {
    VolumeSchedule schedule(kRate);
    schedule.setPosition(4800, running(2400, kT0));
    EXPECT_FALSE(schedule.request(kQuiet, 4800, kT0));
    // The PCM underran and was prepared again: the frames before the change
    // all played, the 1000 written since do not play yet.
    schedule.setPosition(5800, stopped(4800));
    EXPECT_EQ(schedule.nextDueNs(), kT0);
    EXPECT_EQ(schedule.takeDue(kT0), kQuiet);
}

TEST(VolumeScheduleTest, LongRunsDoNotOverflow) {
    VolumeSchedule schedule(192000);
    // A day of playback at 192 kHz, and a position that is a year old.
    constexpr uint64_t kDay = 192000ull * 86400;
    schedule.setPosition(kDay, running(kDay - 8192, kT0));
    EXPECT_FALSE(schedule.request(kQuiet, kDay, kT0));
    EXPECT_EQ(schedule.presentedAt(kT0 + 365 * 86400 * kSecond), kDay);
    EXPECT_EQ(schedule.takeDue(kT0 + 365 * 86400 * kSecond), kQuiet);
    EXPECT_EQ(schedule.presentedAt(std::numeric_limits<int64_t>::max()), kDay);
}

TEST(VolumeScheduleTest, ResetDropsEverything) {
    VolumeSchedule schedule(kRate);
    schedule.setPosition(4800, running(0, kT0));
    EXPECT_FALSE(schedule.request(kQuiet, 4800, kT0));
    schedule.reset();
    EXPECT_TRUE(schedule.empty());
    EXPECT_EQ(schedule.takeDue(kT0 + kSecond), std::nullopt);
    EXPECT_EQ(schedule.presentedAt(kT0 + kSecond), 0u);
    // A new PCM: nothing written, due at once.
    EXPECT_TRUE(schedule.request(kLoud, 0, kT0 + kSecond));
}

TEST(VolumeScheduleTest, ReopenedWithoutResetDropsLaterChanges) {
    VolumeSchedule schedule(kRate);
    schedule.setPosition(4800, running(0, kT0));
    EXPECT_FALSE(schedule.request(kQuiet, 4800, kT0));
    schedule.setPosition(960, stopped(0));
    EXPECT_FALSE(schedule.request(kLoud, 960, kT0));
    EXPECT_EQ(schedule.size(), 1u);
    schedule.setPosition(960, running(0, kT0));
    EXPECT_EQ(schedule.takeDue(kT0 + 20 * kMs), kLoud);
}

}  // namespace
}  // namespace aidl::android::hardware::audio::core::p30
