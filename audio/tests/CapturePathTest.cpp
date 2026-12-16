/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "CapturePath.h"
#include "FakeMicMixer.h"

using ::aidl::vendor::nyquist::hardware::audio::mic::HighPassFilter;

namespace aidl::android::hardware::audio::core::p30 {
namespace {

using namespace mic_controls;
using Strings = std::vector<std::string>;

// The MediaTek kernel's controls; CapturePathAckTest has the other kernel's.
constexpr const char* kGain = kMtk.gain;
constexpr const char* kHighPassFilter = kMtk.highPassFilter;
constexpr const char* kRoute = kMtk.route;
constexpr const char* kLeftAdc = kMtk.adc;
constexpr const char* kRightAdc = kMtk.unusedAdc;

class CapturePathTest : public ::testing::Test {
  protected:
    void SetUp() override {
        mixer = std::make_shared<FakeMicMixer>(kMtk);
        // A HAL that died while recording left the ADC up.
        mixer->force(kLeftAdc, "On");
        mixer->force(kRoute, "Headset");
        path = std::make_unique<CapturePath>(std::make_shared<MicControls>(mixer, kMtk), 0, 1);
        path->setListener([this] { ++notifications; });
        mixer->clearChanges();
    }

    std::shared_ptr<FakeMicMixer> mixer;
    std::unique_ptr<CapturePath> path;
    std::atomic<int> notifications = 0;
    const int a = 0, b = 0;  // Two streams, by address.
};

TEST_F(CapturePathTest, StartsIdle) {
    EXPECT_EQ(mixer->item(kLeftAdc), "Off");
    EXPECT_EQ(mixer->item(kRightAdc), "Off");
    EXPECT_EQ(mixer->item(kRoute), "Automatic");
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{3, 3}));
    EXPECT_EQ(mixer->item(kHighPassFilter), "35Hz");
    EXPECT_EQ(path->pcmCard(), 0);
    EXPECT_EQ(path->pcmDevice(), 1);
    EXPECT_FALSE(path->status().recording);
}

TEST_F(CapturePathTest, RoutesBeforePoweringUp) {
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kBuiltIn, false, 48000));
    EXPECT_EQ(mixer->changes(), (Strings{"Mic Select=Onboard", "Audio_ADC_1_Switch=On"}));
    const CapturePath::Status status = path->status();
    EXPECT_TRUE(status.recording);
    EXPECT_EQ(status.input, MicRoute::kBuiltIn);
    EXPECT_EQ(status.sampleRate, 48000u);
    EXPECT_FALSE(status.unprocessed);
    EXPECT_GE(notifications, 1);
}

TEST_F(CapturePathTest, ClosesThePcmBeforePoweringDown) {
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kBuiltIn, false, 16000));
    std::string adcWhileClosing;
    path->release(&a, [&] { adcWhileClosing = mixer->item(kLeftAdc); });
    EXPECT_EQ(adcWhileClosing, "On");
    EXPECT_EQ(mixer->item(kLeftAdc), "Off");
    EXPECT_FALSE(path->status().recording);
}

TEST_F(CapturePathTest, ReleaseOfANonOwnerOnlyClosesItsPcm) {
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kBuiltIn, false, 16000));
    bool closed = false;
    path->release(&b, [&] { closed = true; });
    EXPECT_TRUE(closed);
    EXPECT_EQ(mixer->item(kLeftAdc), "On");
    EXPECT_TRUE(path->status().recording);
}

TEST_F(CapturePathTest, UnprocessedRecordingsUseTheFixedTuning) {
    std::string error;
    ASSERT_TRUE(path->setUserTuning({.gainDb = 24, .highPassFilter = HighPassFilter::HZ_75},
                                    &error));
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{4, 4}));
    EXPECT_EQ(mixer->item(kHighPassFilter), "75Hz");

    ASSERT_TRUE(path->claim(&a, false, MicRoute::kBuiltIn, true, 16000));
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{3, 3}));
    EXPECT_EQ(mixer->item(kHighPassFilter), "Off");
    EXPECT_TRUE(path->status().unprocessed);

    // The user's tuning waits for a processed recording.
    ASSERT_TRUE(path->setUserTuning({.gainDb = 12, .highPassFilter = HighPassFilter::HZ_50},
                                    &error));
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{3, 3}));
    EXPECT_EQ(mixer->item(kHighPassFilter), "Off");

    path->setUnprocessed(&a, false);
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{2, 2}));
    EXPECT_EQ(mixer->item(kHighPassFilter), "50Hz");

    path->setUnprocessed(&a, true);
    EXPECT_EQ(mixer->item(kHighPassFilter), "Off");
    path->release(&a);
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{2, 2}));
    EXPECT_EQ(mixer->item(kHighPassFilter), "50Hz");
}

TEST_F(CapturePathTest, RefusedTuningLeavesTheDriverAsItWas) {
    mixer->failWrites(kHighPassFilter);
    std::string error;
    EXPECT_FALSE(path->setUserTuning({.gainDb = 6, .highPassFilter = HighPassFilter::HZ_5},
                                     &error));
    EXPECT_NE(error.find(kHighPassFilter), std::string::npos);
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{3, 3}));
    EXPECT_EQ(path->userTuning(), MicTuning{});
}

TEST_F(CapturePathTest, GainsOffTheStepsAreRefused) {
    std::string error;
    EXPECT_FALSE(path->setUserTuning({.gainDb = 9}, &error));
    EXPECT_FALSE(path->setUserTuning({.gainDb = 30}, &error));
    EXPECT_FALSE(path->setUserTuning({.gainDb = -6}, &error));
    EXPECT_EQ(mixer->values(kGain), (std::vector<long>{3, 3}));
}

TEST_F(CapturePathTest, ClaimFailsAtOnceWithoutPreempting) {
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kBuiltIn, false, 48000));
    EXPECT_FALSE(path->claim(&b, false, MicRoute::kBuiltIn, false, 48000));
    EXPECT_FALSE(path->shouldYield(&a));
}

TEST_F(CapturePathTest, PreemptionWaitsForTheOwnerToYield) {
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kBuiltIn, false, 48000));
    std::atomic<bool> stop = false;
    std::atomic<bool> adcOnWhenYielding = false;
    std::thread owner([&] {
        while (!stop) {
            if (path->shouldYield(&a)) {
                path->release(&a, [&] { adcOnWhenYielding = mixer->item(kLeftAdc) == "On"; });
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });
    EXPECT_TRUE(path->claim(&b, true, MicRoute::kBuiltIn, true, 16000));
    stop = true;
    owner.join();
    EXPECT_TRUE(adcOnWhenYielding);
    EXPECT_EQ(mixer->item(kLeftAdc), "On");
    EXPECT_EQ(path->status().sampleRate, 16000u);
    EXPECT_FALSE(path->shouldYield(&b));
}

TEST_F(CapturePathTest, PreemptionGivesUpOnAnOwnerThatDoesNotYield) {
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kBuiltIn, false, 48000));
    const auto start = std::chrono::steady_clock::now();
    EXPECT_FALSE(path->claim(&b, true, MicRoute::kBuiltIn, false, 48000));
    EXPECT_GE(std::chrono::steady_clock::now() - start, CapturePath::kYieldTimeout);
    // The request is withdrawn with the claim.
    EXPECT_FALSE(path->shouldYield(&a));
    EXPECT_TRUE(path->status().recording);
}

TEST_F(CapturePathTest, AFailedSetUpLeavesTheUplinkFree) {
    mixer->failWrites(kLeftAdc);
    EXPECT_FALSE(path->claim(&a, false, MicRoute::kBuiltIn, false, 48000));
    EXPECT_FALSE(path->status().recording);
    mixer->failWrites(kLeftAdc, false);
    EXPECT_TRUE(path->claim(&b, false, MicRoute::kBuiltIn, false, 48000));
}

TEST_F(CapturePathTest, RoutesFollowTheStream) {
    path->setHeadsetConnected(true);
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kHeadset, false, 48000));
    EXPECT_EQ(mixer->item(kRoute), "Headset");
    EXPECT_EQ(path->status().input, MicRoute::kHeadset);
    path->setRoute(&a, MicRoute::kBuiltIn);
    EXPECT_EQ(mixer->item(kRoute), "Onboard");
    // Only the owner routes the uplink.
    path->setRoute(&b, MicRoute::kHeadset);
    EXPECT_EQ(mixer->item(kRoute), "Onboard");
}

TEST_F(CapturePathTest, AnUnpluggedHeadsetHandsOverToTheBuiltInMicrophone) {
    path->setHeadsetConnected(true);
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kHeadset, false, 48000));
    path->setHeadsetConnected(false);
    EXPECT_EQ(mixer->item(kRoute), "Onboard");
    EXPECT_EQ(mixer->item(kLeftAdc), "On");
    EXPECT_EQ(path->status().input, MicRoute::kBuiltIn);
    path->setHeadsetConnected(true);
    EXPECT_EQ(mixer->item(kRoute), "Headset");
}

TEST_F(CapturePathTest, AHeadsetRouteWithoutAHeadsetRecordsTheBuiltInMicrophone) {
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kHeadset, false, 48000));
    EXPECT_EQ(mixer->item(kRoute), "Onboard");
}

TEST_F(CapturePathTest, AutomaticFollowsTheJack) {
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kAutomatic, false, 48000));
    EXPECT_EQ(mixer->item(kRoute), "Automatic");
    EXPECT_EQ(path->status().input, MicRoute::kBuiltIn);
    path->setHeadsetConnected(true);
    EXPECT_EQ(mixer->item(kRoute), "Automatic");
    EXPECT_EQ(path->status().input, MicRoute::kHeadset);
}

TEST_F(CapturePathTest, MuteIsReportedAndNotified) {
    EXPECT_FALSE(path->isMicMuted());
    const int before = notifications;
    path->setMicMute(true);
    EXPECT_TRUE(path->isMicMuted());
    EXPECT_TRUE(path->status().muted);
    EXPECT_EQ(notifications, before + 1);
    path->setMicMute(true);
    EXPECT_EQ(notifications, before + 1);
}

// The Android Common Kernel's drivers: DAPM powers the ADC with the stream
// once "Mic Type Mux" connects it, and the codec does not follow the
// jack, so the HAL picks the input of Automatic recordings.
class CapturePathAckTest : public ::testing::Test {
  protected:
    void SetUp() override {
        mixer = std::make_shared<FakeMicMixer>(kAck);
        // A HAL that died while recording left the ADC connected.
        mixer->force(kAck.adc, "ACC");
        mixer->force(kAck.route, "AIN1");
        path = std::make_unique<CapturePath>(std::make_shared<MicControls>(mixer, kAck), 0, 2);
        mixer->clearChanges();
    }

    std::shared_ptr<FakeMicMixer> mixer;
    std::unique_ptr<CapturePath> path;
    const int a = 0;
};

TEST_F(CapturePathAckTest, StartsIdleWithTheUplinkRouted) {
    EXPECT_EQ(mixer->item(kAck.adc), "Idle");
    EXPECT_EQ(mixer->item(kAck.unusedAdc), "None");
    EXPECT_EQ(mixer->item(kAck.route), "AIN0");
    EXPECT_EQ(mixer->values(kAck.gain), (std::vector<long>{3, 3}));
    EXPECT_EQ(mixer->item(kAck.highPassFilter), "35Hz");
    for (const char* route : kAck.uplinkRouteCtls) {
        EXPECT_EQ(mixer->values(route), (std::vector<long>{1})) << route;
    }
}

TEST_F(CapturePathAckTest, RoutesBeforeConnectingTheAdc) {
    path->setHeadsetConnected(true);
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kHeadset, false, 48000));
    EXPECT_EQ(mixer->changes(), (Strings{"PGA L Mux=AIN1", "Mic Type Mux=ACC"}));
    std::string adcWhileClosing;
    path->release(&a, [&] { adcWhileClosing = mixer->item(kAck.adc); });
    EXPECT_EQ(adcWhileClosing, "ACC");
    EXPECT_EQ(mixer->item(kAck.adc), "Idle");
}

TEST_F(CapturePathAckTest, AutomaticFollowsTheJackInTheHal) {
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kAutomatic, false, 48000));
    EXPECT_EQ(mixer->item(kAck.route), "AIN0");
    EXPECT_EQ(path->status().input, MicRoute::kBuiltIn);
    path->setHeadsetConnected(true);
    EXPECT_EQ(mixer->item(kAck.route), "AIN1");
    EXPECT_EQ(path->status().input, MicRoute::kHeadset);
    path->setHeadsetConnected(false);
    EXPECT_EQ(mixer->item(kAck.route), "AIN0");
    EXPECT_EQ(path->status().input, MicRoute::kBuiltIn);
}

TEST_F(CapturePathAckTest, AutomaticPicksTheHeadsetPluggedBeforeTheClaim) {
    path->setHeadsetConnected(true);
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kAutomatic, false, 48000));
    EXPECT_EQ(mixer->item(kAck.route), "AIN1");
    EXPECT_EQ(mixer->item(kAck.adc), "ACC");
}

TEST_F(CapturePathAckTest, AHeadsetRouteWithoutAHeadsetRecordsTheBuiltInMicrophone) {
    ASSERT_TRUE(path->claim(&a, false, MicRoute::kHeadset, false, 48000));
    EXPECT_EQ(mixer->item(kAck.route), "AIN0");
    EXPECT_EQ(path->status().input, MicRoute::kBuiltIn);
}

TEST_F(CapturePathAckTest, TuningGoesToTheUpstreamControls) {
    std::string error;
    ASSERT_TRUE(path->setUserTuning({.gainDb = 24, .highPassFilter = HighPassFilter::HZ_75},
                                    &error))
            << error;
    EXPECT_EQ(mixer->values(kAck.gain), (std::vector<long>{4, 4}));
    EXPECT_EQ(mixer->item(kAck.highPassFilter), "75Hz");
}

}  // namespace
}  // namespace aidl::android::hardware::audio::core::p30
