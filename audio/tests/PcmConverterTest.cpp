/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

#include <gtest/gtest.h>

#include "PcmConverter.h"

namespace aidl::android::hardware::audio::core::p30 {
namespace {

constexpr int32_t kMax24 = (1 << 23) - 1;
constexpr int32_t kMin24 = -(1 << 23);
constexpr int32_t kFullScalePositive = 0x7fffff00;
constexpr int32_t kFullScaleNegative = std::numeric_limits<int32_t>::min();

int32_t msbAligned(int32_t sample24) {
    return static_cast<int32_t>(static_cast<uint32_t>(sample24) << 8);
}

// The float for 'steps' 24-bit steps (2^-23 each), exact when representable.
float floatFromSteps(double steps) {
    return static_cast<float>(steps / 8388608.0);
}

TEST(S32FromFloatTest, Every16BitValueIsExact) {
    for (int32_t v = std::numeric_limits<int16_t>::min(); v <= std::numeric_limits<int16_t>::max();
         ++v) {
        ASSERT_EQ(s32FromFloat(static_cast<float>(v) / 32768.0f),
                  static_cast<int32_t>(static_cast<uint32_t>(v) << 16))
                << v;
    }
}

TEST(S32FromFloatTest, Every24BitValueIsExact) {
    for (int32_t v = kMin24; v <= kMax24; ++v) {
        const float f = static_cast<float>(v) / 8388608.0f;
        ASSERT_EQ(static_cast<double>(f) * 8388608.0, v) << "not representable: " << v;
        ASSERT_EQ(s32FromFloat(f), msbAligned(v)) << v;
    }
}

TEST(S32FromFloatTest, RoundsBelowTheLsbToNearest) {
    for (int32_t v : {-1000, -2, -1, 0, 1, 2, 1000, kMax24 - 1, kMin24 + 1}) {
        SCOPED_TRACE(v);
        // A quarter step needs 25 significant bits; use it where it fits.
        if (std::abs(v) < (1 << 22)) {
            EXPECT_EQ(s32FromFloat(floatFromSteps(v + 0.25)), msbAligned(v));
            EXPECT_EQ(s32FromFloat(floatFromSteps(v - 0.25)), msbAligned(v));
            EXPECT_EQ(s32FromFloat(floatFromSteps(v + 0.75)), msbAligned(v + 1));
            EXPECT_EQ(s32FromFloat(floatFromSteps(v - 0.75)), msbAligned(v - 1));
        }
        // Halfway between two steps: to the even one.
        const int32_t up = (v % 2 == 0) ? v : v + 1;
        const int32_t down = (v % 2 == 0) ? v : v - 1;
        EXPECT_EQ(s32FromFloat(floatFromSteps(v + 0.5)), msbAligned(up));
        EXPECT_EQ(s32FromFloat(floatFromSteps(v - 0.5)), msbAligned(down));
    }
    // The smallest values round to zero, of either sign.
    EXPECT_EQ(s32FromFloat(std::numeric_limits<float>::denorm_min()), 0);
    EXPECT_EQ(s32FromFloat(-std::numeric_limits<float>::denorm_min()), 0);
    EXPECT_EQ(s32FromFloat(-0.0f), 0);
}

TEST(S32FromFloatTest, SaturatesAtFullScale) {
    EXPECT_EQ(s32FromFloat(1.0f), kFullScalePositive);
    EXPECT_EQ(s32FromFloat(-1.0f), kFullScaleNegative);
    // Just below +1.0 rounds up to 2^23, which does not fit either.
    EXPECT_EQ(s32FromFloat(std::nextafter(1.0f, 0.0f)), kFullScalePositive);
    EXPECT_EQ(s32FromFloat(std::nextafter(-1.0f, 0.0f)), kFullScaleNegative);
    for (float f : {1.5f, 2.0f, 1e10f, std::numeric_limits<float>::max(),
                    std::numeric_limits<float>::infinity()}) {
        SCOPED_TRACE(f);
        EXPECT_EQ(s32FromFloat(f), kFullScalePositive);
        EXPECT_EQ(s32FromFloat(-f), kFullScaleNegative);
    }
}

TEST(S32FromFloatTest, NanIsSilence) {
    EXPECT_EQ(s32FromFloat(std::numeric_limits<float>::quiet_NaN()), 0);
    EXPECT_EQ(s32FromFloat(-std::numeric_limits<float>::quiet_NaN()), 0);
    EXPECT_EQ(s32FromFloat(std::numeric_limits<float>::signaling_NaN()), 0);
}

TEST(S32FromQ8_23Test, Every24BitValueIsShifted) {
    for (int32_t v = kMin24; v <= kMax24; ++v) {
        ASSERT_EQ(s32FromQ8_23(v), msbAligned(v)) << v;
    }
}

TEST(S32FromQ8_23Test, SaturatesBeyondThe24BitRange) {
    EXPECT_EQ(s32FromQ8_23(kMax24 + 1), kFullScalePositive);
    EXPECT_EQ(s32FromQ8_23(0x00ffffff), kFullScalePositive);
    EXPECT_EQ(s32FromQ8_23(std::numeric_limits<int32_t>::max()), kFullScalePositive);
    EXPECT_EQ(s32FromQ8_23(kMin24 - 1), kFullScaleNegative);
    EXPECT_EQ(s32FromQ8_23(-0x01000000), kFullScaleNegative);
    EXPECT_EQ(s32FromQ8_23(std::numeric_limits<int32_t>::min()), kFullScaleNegative);
}

TEST(S32FromPacked24Test, LeastSignificantByteFirst) {
    const uint8_t positive[] = {0x56, 0x34, 0x12};
    EXPECT_EQ(s32FromPacked24(positive), 0x12345600);
    const uint8_t negative[] = {0x01, 0x00, 0x80};
    EXPECT_EQ(s32FromPacked24(negative), static_cast<int32_t>(0x80000100u));
    const uint8_t max[] = {0xff, 0xff, 0x7f};
    EXPECT_EQ(s32FromPacked24(max), kFullScalePositive);
    const uint8_t min[] = {0x00, 0x00, 0x80};
    EXPECT_EQ(s32FromPacked24(min), kFullScaleNegative);
    const uint8_t minusOne[] = {0xff, 0xff, 0xff};
    EXPECT_EQ(s32FromPacked24(minusOne), -256);
}

TEST(S32FromPacked24Test, Every24BitValueIsShifted) {
    for (int32_t v = kMin24; v <= kMax24; ++v) {
        const auto u = static_cast<uint32_t>(v);
        const uint8_t bytes[] = {static_cast<uint8_t>(u), static_cast<uint8_t>(u >> 8),
                                 static_cast<uint8_t>(u >> 16)};
        ASSERT_EQ(s32FromPacked24(bytes), msbAligned(v)) << v;
    }
}

TEST(PcmConverterTest, Support) {
    for (auto format : {SampleFormat::kInt16, SampleFormat::kInt32, SampleFormat::kFloat,
                        SampleFormat::kQ8_23, SampleFormat::kPacked24}) {
        EXPECT_TRUE(PcmConverter::isSupported(format, 1));
        EXPECT_TRUE(PcmConverter::isSupported(format, 2));
        EXPECT_FALSE(PcmConverter::isSupported(format, 0));
        EXPECT_FALSE(PcmConverter::isSupported(format, 3));
        EXPECT_FALSE(PcmConverter::isSupported(format, 8));
    }
}

TEST(PcmConverterTest, Layout) {
    struct Expected {
        SampleFormat format;
        size_t channels;
        PcmWord word;
        size_t pcmFrameSize;
        size_t streamFrameSize;
        bool passthrough;
    };
    for (const auto& e : std::vector<Expected>{
                 {SampleFormat::kInt16, 2, PcmWord::kS16, 4, 4, true},
                 {SampleFormat::kInt16, 1, PcmWord::kS16, 4, 2, false},
                 {SampleFormat::kInt32, 2, PcmWord::kS32, 8, 8, true},
                 {SampleFormat::kInt32, 1, PcmWord::kS32, 8, 4, false},
                 {SampleFormat::kFloat, 2, PcmWord::kS32, 8, 8, false},
                 {SampleFormat::kFloat, 1, PcmWord::kS32, 8, 4, false},
                 {SampleFormat::kQ8_23, 2, PcmWord::kS32, 8, 8, false},
                 {SampleFormat::kQ8_23, 1, PcmWord::kS32, 8, 4, false},
                 {SampleFormat::kPacked24, 2, PcmWord::kS32, 8, 6, false},
                 {SampleFormat::kPacked24, 1, PcmWord::kS32, 8, 3, false},
         }) {
        SCOPED_TRACE(static_cast<int>(e.format) * 10 + e.channels);
        const PcmConverter converter(e.format, e.channels);
        EXPECT_EQ(converter.pcmWord(), e.word);
        EXPECT_EQ(converter.pcmFrameSize(), e.pcmFrameSize);
        EXPECT_EQ(converter.streamFrameSize(), e.streamFrameSize);
        EXPECT_EQ(converter.isPassthrough(), e.passthrough);
    }
}

// Converts 'src' with a converter for 'format' and 'channels', reading it
// from an odd address: the stream's buffer carries no alignment guarantee.
template <typename Out>
std::vector<Out> convert(SampleFormat format, size_t channels, const void* src, size_t frames) {
    const PcmConverter converter(format, channels);
    std::vector<uint8_t> unaligned(frames * converter.streamFrameSize() + 1);
    std::memcpy(unaligned.data() + 1, src, frames * converter.streamFrameSize());
    std::vector<Out> out(frames * 2);
    converter.convert(unaligned.data() + 1, out.data(), frames);
    return out;
}

TEST(PcmConverterTest, Int16) {
    const int16_t stereo[] = {1, -2, 32767, -32768};
    EXPECT_EQ(convert<int16_t>(SampleFormat::kInt16, 2, stereo, 2),
              (std::vector<int16_t>{1, -2, 32767, -32768}));
    const int16_t mono[] = {1, -2, 32767, -32768};
    EXPECT_EQ(convert<int16_t>(SampleFormat::kInt16, 1, mono, 4),
              (std::vector<int16_t>{1, 1, -2, -2, 32767, 32767, -32768, -32768}));
}

TEST(PcmConverterTest, Int32) {
    const int32_t stereo[] = {1, -2, 0x7fffffff, kFullScaleNegative};
    EXPECT_EQ(convert<int32_t>(SampleFormat::kInt32, 2, stereo, 2),
              (std::vector<int32_t>{1, -2, 0x7fffffff, kFullScaleNegative}));
    const int32_t mono[] = {0x12345678, -0x12345678};
    EXPECT_EQ(convert<int32_t>(SampleFormat::kInt32, 1, mono, 2),
              (std::vector<int32_t>{0x12345678, 0x12345678, -0x12345678, -0x12345678}));
}

TEST(PcmConverterTest, Float) {
    const float stereo[] = {0.5f, -0.25f, 1.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(),
                            2.0f};
    EXPECT_EQ(convert<int32_t>(SampleFormat::kFloat, 2, stereo, 3),
              (std::vector<int32_t>{0x40000000, -0x20000000, kFullScalePositive,
                                    kFullScaleNegative, 0, kFullScalePositive}));
    const float mono[] = {0.5f, -1.0f};
    EXPECT_EQ(convert<int32_t>(SampleFormat::kFloat, 1, mono, 2),
              (std::vector<int32_t>{0x40000000, 0x40000000, kFullScaleNegative,
                                    kFullScaleNegative}));
}

TEST(PcmConverterTest, Q8_23) {
    const int32_t stereo[] = {0x00123456, -0x00123456, 0x01000000, -0x01000000};
    EXPECT_EQ(convert<int32_t>(SampleFormat::kQ8_23, 2, stereo, 2),
              (std::vector<int32_t>{0x12345600, -0x12345600, kFullScalePositive,
                                    kFullScaleNegative}));
    const int32_t mono[] = {0x00400000, kMin24};
    EXPECT_EQ(convert<int32_t>(SampleFormat::kQ8_23, 1, mono, 2),
              (std::vector<int32_t>{0x40000000, 0x40000000, kFullScaleNegative,
                                    kFullScaleNegative}));
}

TEST(PcmConverterTest, Packed24) {
    const uint8_t stereo[] = {0x56, 0x34, 0x12, 0x00, 0x00, 0x80,
                              0xff, 0xff, 0x7f, 0xff, 0xff, 0xff};
    EXPECT_EQ(convert<int32_t>(SampleFormat::kPacked24, 2, stereo, 2),
              (std::vector<int32_t>{0x12345600, kFullScaleNegative, kFullScalePositive, -256}));
    const uint8_t mono[] = {0x56, 0x34, 0x12, 0x00, 0x00, 0x80};
    EXPECT_EQ(convert<int32_t>(SampleFormat::kPacked24, 1, mono, 2),
              (std::vector<int32_t>{0x12345600, 0x12345600, kFullScaleNegative,
                                    kFullScaleNegative}));
}

// Every format carries the same 24-bit signal to the same PCM words.
TEST(PcmConverterTest, FormatsAgreeOnThe24BitGrid) {
    const std::vector<int32_t> samples = {0, 1, -1, 0x123456, -0x123456, kMax24, kMin24};
    std::vector<float> floats;
    std::vector<uint8_t> packed;
    for (int32_t v : samples) {
        floats.push_back(static_cast<float>(v) / 8388608.0f);
        const auto u = static_cast<uint32_t>(v);
        packed.insert(packed.end(), {static_cast<uint8_t>(u), static_cast<uint8_t>(u >> 8),
                                     static_cast<uint8_t>(u >> 16)});
    }
    std::vector<int32_t> expected;
    for (int32_t v : samples) expected.insert(expected.end(), 2, msbAligned(v));
    EXPECT_EQ(convert<int32_t>(SampleFormat::kFloat, 1, floats.data(), samples.size()), expected);
    EXPECT_EQ(convert<int32_t>(SampleFormat::kQ8_23, 1, samples.data(), samples.size()),
              expected);
    EXPECT_EQ(convert<int32_t>(SampleFormat::kPacked24, 1, packed.data(), samples.size()),
              expected);
}

TEST(PcmConverterTest, PassthroughConvertCopies) {
    const int32_t stereo[] = {1, 2, 3, 4};
    EXPECT_EQ(convert<int32_t>(SampleFormat::kInt32, 2, stereo, 2),
              (std::vector<int32_t>{1, 2, 3, 4}));
}

}  // namespace
}  // namespace aidl::android::hardware::audio::core::p30
