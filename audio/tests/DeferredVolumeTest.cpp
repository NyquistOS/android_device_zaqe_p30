/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "DeferredVolume.h"

namespace aidl::android::hardware::audio::core::p30 {
namespace {

using namespace std::chrono_literals;

constexpr uint32_t kRate = 48000;
constexpr int64_t kMs = 1'000'000;
constexpr int64_t kT0 = 1'000'000 * kMs;

constexpr StereoVolume kQuiet{0.5f, 0.5f};
constexpr StereoVolume kLoud{1.0f, 1.0f};
constexpr StereoVolume kMute{0.0f, 0.0f};

VolumeSchedule::Position running(uint64_t presented, int64_t timeNs) {
    return {.presented = presented, .timeNs = timeNs, .running = true};
}

// Records what is applied, from which thread and when.
class Recorder {
  public:
    struct Applied {
        StereoVolume volume;
        std::thread::id thread;
        int64_t realNs;
    };

    DeferredVolume::Apply apply() {
        return [this](const StereoVolume& volume) {
            std::lock_guard guard(mLock);
            mApplied.push_back({volume, std::this_thread::get_id(),
                                DeferredVolume::monotonicNowNs()});
            mChanged.notify_all();
        };
    }

    // Waits up to 'timeout' for 'count' applications, and returns them all.
    std::vector<Applied> waitFor(size_t count, std::chrono::milliseconds timeout = 2s) {
        std::unique_lock lock(mLock);
        mChanged.wait_for(lock, timeout, [&] { return mApplied.size() >= count; });
        return mApplied;
    }

    std::vector<Applied> applied() {
        std::lock_guard guard(mLock);
        return mApplied;
    }

  private:
    std::mutex mLock;
    std::condition_variable mChanged;
    std::vector<Applied> mApplied;
};

class FakeClock {
  public:
    DeferredVolume::Clock clock() {
        return [this] { return mNowNs.load(); };
    }
    void set(int64_t nowNs) { mNowNs = nowNs; }

  private:
    std::atomic<int64_t> mNowNs{kT0};
};

TEST(DeferredVolumeTest, DueChangeAppliesAtOnceOnTheCaller) {
    Recorder recorder;
    FakeClock clock;
    DeferredVolume volume(kRate, recorder.apply(), clock.clock());
    volume.request(kQuiet, 0);
    const auto applied = recorder.applied();
    ASSERT_EQ(applied.size(), 1u);
    EXPECT_EQ(applied[0].volume, kQuiet);
    EXPECT_EQ(applied[0].thread, std::this_thread::get_id());
}

TEST(DeferredVolumeTest, QueuedChangeAppliesWhenDue) {
    Recorder recorder;
    FakeClock clock;
    DeferredVolume volume(kRate, recorder.apply(), clock.clock());
    volume.setPosition(4800, running(2400, kT0));
    volume.request(kQuiet, 4800);
    // Due at kT0 + 50 ms of the fake clock, which stands still.
    EXPECT_TRUE(recorder.waitFor(1, 100ms).empty());
    clock.set(kT0 + 50 * kMs);
    // A position update wakes the thread up to look again.
    volume.setPosition(4800, running(2400, kT0));
    const auto applied = recorder.waitFor(1);
    ASSERT_EQ(applied.size(), 1u);
    EXPECT_EQ(applied[0].volume, kQuiet);
    EXPECT_NE(applied[0].thread, std::this_thread::get_id());
}

TEST(DeferredVolumeTest, AppliesOnTime) {
    Recorder recorder;
    DeferredVolume volume(kRate, recorder.apply());
    const int64_t startNs = DeferredVolume::monotonicNowNs();
    // 2400 frames queued: 50 ms.
    volume.setPosition(2400, running(0, startNs));
    volume.request(kQuiet, 2400);
    const auto applied = recorder.waitFor(1);
    ASSERT_EQ(applied.size(), 1u);
    EXPECT_GE(applied[0].realNs, startNs + 50 * kMs);
    // Generous: the test may run on a loaded machine.
    EXPECT_LT(applied[0].realNs, startNs + 250 * kMs);
}

TEST(DeferredVolumeTest, ChangesApplyInOrder) {
    Recorder recorder;
    FakeClock clock;
    DeferredVolume volume(kRate, recorder.apply(), clock.clock());
    volume.setPosition(480, running(0, kT0));
    volume.request(kQuiet, 480);
    volume.setPosition(960, running(0, kT0));
    volume.request(kMute, 960);
    volume.setPosition(1440, running(0, kT0));
    volume.request(kLoud, 1440);
    for (int i = 1; i <= 3; ++i) {
        clock.set(kT0 + i * 10 * kMs);
        volume.setPosition(1440, running(0, kT0));
        ASSERT_EQ(recorder.waitFor(i).size(), static_cast<size_t>(i));
    }
    const auto applied = recorder.applied();
    ASSERT_EQ(applied.size(), 3u);
    EXPECT_EQ(applied[0].volume, kQuiet);
    EXPECT_EQ(applied[1].volume, kMute);
    EXPECT_EQ(applied[2].volume, kLoud);
}

TEST(DeferredVolumeTest, WaitsForThePcmToStart) {
    Recorder recorder;
    FakeClock clock;
    DeferredVolume volume(kRate, recorder.apply(), clock.clock());
    volume.setPosition(1024, {.presented = 0, .timeNs = kT0, .running = false});
    volume.request(kQuiet, 1024);
    clock.set(kT0 + 1000 * kMs);
    volume.setPosition(1024, {.presented = 0, .timeNs = kT0, .running = false});
    EXPECT_TRUE(recorder.waitFor(1, 100ms).empty());
    // It runs, and has played the frames before the change.
    volume.setPosition(2048, running(1024, kT0 + 1000 * kMs));
    ASSERT_EQ(recorder.waitFor(1).size(), 1u);
}

TEST(DeferredVolumeTest, ResetDropsQueuedChanges) {
    Recorder recorder;
    FakeClock clock;
    DeferredVolume volume(kRate, recorder.apply(), clock.clock());
    volume.setPosition(4800, running(0, kT0));
    volume.request(kQuiet, 4800);
    volume.reset();
    clock.set(kT0 + 1000 * kMs);
    volume.setPosition(4800, running(0, kT0));
    EXPECT_TRUE(recorder.waitFor(1, 100ms).empty());
    // Still usable afterwards, as for a new PCM.
    volume.request(kLoud, 0);
    volume.setPosition(480, running(0, kT0 + 1000 * kMs));
    volume.request(kMute, 480);
    clock.set(kT0 + 1010 * kMs);
    volume.setPosition(480, running(0, kT0 + 1000 * kMs));
    const auto applied = recorder.waitFor(2);
    ASSERT_EQ(applied.size(), 2u);
    EXPECT_EQ(applied[0].volume, kLoud);
    EXPECT_EQ(applied[1].volume, kMute);
}

TEST(DeferredVolumeTest, NothingAppliesAfterStop) {
    Recorder recorder;
    FakeClock clock;
    DeferredVolume volume(kRate, recorder.apply(), clock.clock());
    volume.setPosition(4800, running(0, kT0));
    volume.request(kQuiet, 4800);
    volume.stop();
    clock.set(kT0 + 1000 * kMs);
    volume.setPosition(4800, running(0, kT0));
    volume.request(kLoud, 0);
    EXPECT_TRUE(recorder.waitFor(1, 100ms).empty());
}

TEST(DeferredVolumeTest, DestroyedWithQueuedChanges) {
    Recorder recorder;
    {
        DeferredVolume volume(kRate, recorder.apply());
        volume.setPosition(48000 * 60, running(0, DeferredVolume::monotonicNowNs()));
        volume.request(kQuiet, 48000 * 60);
    }
    EXPECT_TRUE(recorder.applied().empty());
}

}  // namespace
}  // namespace aidl::android::hardware::audio::core::p30
