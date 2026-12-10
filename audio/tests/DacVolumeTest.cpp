/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include <android-base/file.h>
#include <gtest/gtest.h>

#include "DacVolume.h"

namespace aidl::android::hardware::audio::core::p30 {
namespace {

// The media volume curve and index range of the device, as the audio policy
// manager sees them.
constexpr char kVolumesFile[] = "audio_policy_volumes.xml";
constexpr char kMediaCurve[] = "P30_MEDIA_VOLUME_CURVE";
// AudioService: MIN_STREAM_VOLUME[STREAM_MUSIC] and ro.config.media_vol_steps.
constexpr int kMediaIndexMin = 0;
constexpr int kMediaIndexMax = 30;

// frameworks/av/services/audiopolicy/common/include/Volume.h
constexpr float kVolumeMinDb = -758;

struct CurvePoint {
    int index;
    int attenuationInMb;
};

std::vector<CurvePoint> readCurve(const std::string& path, const std::string& name) {
    std::ifstream file(path);
    std::stringstream content;
    content << file.rdbuf();
    const std::string xml = content.str();
    const std::string start = "<reference name=\"" + name + "\">";
    const size_t begin = xml.find(start);
    if (begin == std::string::npos) return {};
    const size_t end = xml.find("</reference>", begin);
    if (end == std::string::npos) return {};
    const std::string body = xml.substr(begin + start.size(), end - begin - start.size());
    std::vector<CurvePoint> points;
    const std::regex point(R"(<point>\s*(\d+)\s*,\s*(-?\d+)\s*</point>)");
    for (auto it = std::sregex_iterator(body.begin(), body.end(), point);
         it != std::sregex_iterator(); ++it) {
        points.push_back({std::stoi((*it)[1]), std::stoi((*it)[2])});
    }
    // The policy manager keeps the points sorted by index.
    std::sort(points.begin(), points.end(),
              [](const auto& a, const auto& b) { return a.index < b.index; });
    return points;
}

// VolumeCurve::volIndexToDb() (frameworks/av/services/audiopolicy/engine/
// common/src/VolumeCurve.cpp), operation for operation in float. The final
// "a + n * slope" is evaluated either rounded twice (this file is built with
// -ffp-contract=off) or as one fused multiply-add, as a compiler may
// contract it on a target with FMA.
float volIndexToDb(const std::vector<CurvePoint>& points, int indexInUi, int volIndexMin,
                   int volIndexMax, bool fused) {
    if (indexInUi < volIndexMin) {
        if (indexInUi == 0) return kVolumeMinDb;
        indexInUi = volIndexMin;
    } else if (indexInUi > volIndexMax) {
        indexInUi = volIndexMax;
    }
    const size_t nbCurvePoints = points.size();
    int volIdx;
    if (volIndexMin == volIndexMax) {
        volIdx = volIndexMin;
    } else {
        const int nbSteps = 1 + points[nbCurvePoints - 1].index - points[0].index;
        volIdx = (nbSteps * (indexInUi - volIndexMin)) / (volIndexMax - volIndexMin);
    }
    // SortedVector::orderOf(): where volIdx would be inserted, or where it is.
    const size_t position = std::lower_bound(points.begin(), points.end(), volIdx,
                                             [](const CurvePoint& p, int index) {
                                                 return p.index < index;
                                             }) -
                            points.begin();
    if (position >= nbCurvePoints) return points[nbCurvePoints - 1].attenuationInMb / 100.0f;
    if (position == 0) {
        if (volIdx != points[0].index) return kVolumeMinDb;
        return points[0].attenuationInMb / 100.0f;
    }
    const float before = points[position - 1].attenuationInMb / 100.0f;
    const float after = points[position].attenuationInMb / 100.0f;
    const auto gap = static_cast<float>(points[position].index - points[position - 1].index);
    const float slope = (after - before) / gap;
    const auto offset = static_cast<float>(volIdx - points[position - 1].index);
    return fused ? std::fma(offset, slope, before) : before + offset * slope;
}

// Volume::DbToAmpl(): exp() of a float picks the float overload.
float dbToAmpl(float db) {
    if (db <= kVolumeMinDb) return 0.0f;
    return std::exp(db * 0.115129f);
}

// The same in double precision, to show that the precision of the
// exponential does not matter.
float dbToAmplDouble(float db) {
    if (db <= kVolumeMinDb) return 0.0f;
    return static_cast<float>(std::exp(static_cast<double>(db) * 0.115129));
}

class MediaCurveTest : public ::testing::Test {
  protected:
    void SetUp() override {
        const std::string path = ::android::base::GetExecutableDirectory() + "/" + kVolumesFile;
        mPoints = readCurve(path, kMediaCurve);
        ASSERT_FALSE(mPoints.empty()) << "no " << kMediaCurve << " in " << path;
    }

    std::vector<CurvePoint> mPoints;
};

// Every index of the media volume lands on the 0.5 dB grid of the DACs'
// attenuators, whatever the rounding of the policy manager's arithmetic.
TEST_F(MediaCurveTest, EveryIndexIsOnTheAttenuatorGrid) {
    for (int index = 1; index <= kMediaIndexMax; ++index) {
        SCOPED_TRACE(index);
        const float db = volIndexToDb(mPoints, index, kMediaIndexMin, kMediaIndexMax, false);
        const float fusedDb = volIndexToDb(mPoints, index, kMediaIndexMin, kMediaIndexMax, true);
        EXPECT_EQ(db, fusedDb);
        const float halfDbSteps = db * 2.0f;
        EXPECT_EQ(halfDbSteps, std::trunc(halfDbSteps)) << db << " dB";
        EXPECT_LE(db, 0.0f);
        EXPECT_GE(db, -127.5f);
    }
}

TEST_F(MediaCurveTest, Shape) {
    EXPECT_EQ(volIndexToDb(mPoints, 0, kMediaIndexMin, kMediaIndexMax, false), kVolumeMinDb);
    EXPECT_EQ(volIndexToDb(mPoints, 1, kMediaIndexMin, kMediaIndexMax, false), -70.0f);
    EXPECT_EQ(volIndexToDb(mPoints, kMediaIndexMax, kMediaIndexMin, kMediaIndexMax, false), 0.0f);
    float previousDb = volIndexToDb(mPoints, 1, kMediaIndexMin, kMediaIndexMax, false);
    float previousStep = std::numeric_limits<float>::infinity();
    for (int index = 2; index <= kMediaIndexMax; ++index) {
        SCOPED_TRACE(index);
        const float db = volIndexToDb(mPoints, index, kMediaIndexMin, kMediaIndexMax, false);
        const float step = db - previousDb;
        // Louder at every step, by steps that do not grow towards the top.
        EXPECT_GT(step, 0.0f);
        EXPECT_LE(step, previousStep);
        previousDb = db;
        previousStep = step;
    }
}

// The hardware volume the DACs apply for an index is the volume the mixer
// applies in software for it: the HAL gets Volume::DbToAmpl(dB) (the track's
// final volume, with the player's own volume at 1), and maps it back to the
// step of that very dB.
TEST_F(MediaCurveTest, HardwareVolumeMatchesTheSoftwareVolume) {
    for (int index = 1; index <= kMediaIndexMax; ++index) {
        SCOPED_TRACE(index);
        const float db = volIndexToDb(mPoints, index, kMediaIndexMin, kMediaIndexMax, false);
        const int expectedStep = kDacVolumeMaxStep + static_cast<int>(db * 2.0f);
        for (float volume : {dbToAmpl(db), dbToAmplDouble(db)}) {
            const DacChannelSetting setting = dacChannelSetting(volume);
            EXPECT_FALSE(setting.muted);
            EXPECT_EQ(setting.step, expectedStep) << db << " dB, volume " << volume;
            // A mono stream gets the mean of both channels' volumes.
            EXPECT_EQ(dacChannelSetting((volume + volume) / 2), setting);
        }
    }
}

TEST_F(MediaCurveTest, IndexZeroMutes) {
    const float db = volIndexToDb(mPoints, 0, kMediaIndexMin, kMediaIndexMax, false);
    EXPECT_EQ(dbToAmpl(db), 0.0f);
    EXPECT_TRUE(dacChannelSetting(dbToAmpl(db)).muted);
}

TEST(DacVolumeTest, EveryStepRoundTrips) {
    for (int step = 0; step <= kDacVolumeMaxStep; ++step) {
        SCOPED_TRACE(step);
        const double db = (step - kDacVolumeMaxStep) / 2.0;
        EXPECT_EQ(dacVolumeStep(static_cast<float>(std::pow(10.0, db / 20.0))), step);
        EXPECT_EQ(dacVolumeStep(dbToAmpl(static_cast<float>(db))), step);
    }
}

TEST(DacVolumeTest, RoundsToTheNearestStep) {
    const auto volumeForDb = [](double db) {
        return static_cast<float>(std::pow(10.0, db / 20.0));
    };
    EXPECT_EQ(dacVolumeStep(volumeForDb(-0.2)), kDacVolumeMaxStep);
    EXPECT_EQ(dacVolumeStep(volumeForDb(-0.3)), kDacVolumeMaxStep - 1);
    EXPECT_EQ(dacVolumeStep(volumeForDb(-10.7)), kDacVolumeMaxStep - 21);
    EXPECT_EQ(dacVolumeStep(volumeForDb(-10.8)), kDacVolumeMaxStep - 22);
}

TEST(DacVolumeTest, Limits) {
    EXPECT_EQ(dacVolumeStep(1.0f), kDacVolumeMaxStep);
    EXPECT_EQ(dacVolumeStep(2.0f), kDacVolumeMaxStep);
    EXPECT_EQ(dacVolumeStep(std::numeric_limits<float>::infinity()), kDacVolumeMaxStep);
    // Below the attenuator's range: its floor, not mute.
    for (float volume : {static_cast<float>(std::pow(10.0, -127.8 / 20)), 1e-10f,
                         std::numeric_limits<float>::min(),
                         std::numeric_limits<float>::denorm_min()}) {
        SCOPED_TRACE(volume);
        EXPECT_EQ(dacVolumeStep(volume), 0);
        EXPECT_EQ(dacChannelSetting(volume), (DacChannelSetting{.muted = false, .step = 0}));
    }
    EXPECT_EQ(dacVolumeStep(0.0f), 0);
    EXPECT_EQ(dacVolumeStep(-1.0f), 0);
    EXPECT_EQ(dacVolumeStep(std::numeric_limits<float>::quiet_NaN()), 0);
}

TEST(DacVolumeTest, SilenceMutes) {
    EXPECT_TRUE(dacChannelSetting(0.0f).muted);
    EXPECT_TRUE(dacChannelSetting(-0.0f).muted);
    EXPECT_FALSE(dacChannelSetting(1.0f).muted);
    EXPECT_EQ(dacChannelSetting(1.0f).step, kDacVolumeMaxStep);
}

TEST(DacVolumeTest, RampTime) {
    using std::chrono::microseconds;
    // A full ramp (0 dB to -inf) at the default rate: 3000 dB/s at 48 kHz.
    EXPECT_EQ(dacRampTime(kDacVolumeMaxStep, kDacVolumeRampRateDefault, 48000),
              microseconds(42500));
    EXPECT_EQ(dacRampTime(kDacVolumeMaxStep, kDacVolumeRampRateDefault, 8000),
              microseconds(255000));
    // The fastest and the slowest ramps.
    EXPECT_EQ(dacRampTime(kDacVolumeMaxStep, kDacVolumeRampRateMax, 192000),
              microseconds(2657));  // 2656.25, rounded up
    EXPECT_EQ(dacRampTime(kDacVolumeMaxStep, 0, 8000), microseconds(8160000));
    // Proportional to the distance.
    EXPECT_EQ(dacRampTime(1, kDacVolumeRampRateDefault, 48000), microseconds(167));  // 166.7
    EXPECT_EQ(dacRampTime(0, kDacVolumeRampRateDefault, 48000), microseconds(0));
    // Clamped.
    EXPECT_EQ(dacRampTime(1000, 9, 48000), dacRampTime(kDacVolumeMaxStep, 7, 48000));
    EXPECT_EQ(dacRampTime(-1, -1, 48000), microseconds(0));
    EXPECT_EQ(dacRampTime(1, -1, 0), dacRampTime(1, 0, 1));
}

}  // namespace
}  // namespace aidl::android::hardware::audio::core::p30
