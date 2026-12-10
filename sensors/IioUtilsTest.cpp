/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "IioUtils.h"

#include <gtest/gtest.h>

namespace android::hardware::sensors::p30 {
namespace {

// What the MSA311 driver reports.
constexpr char kMsa311Scales[] = "0.009580 0.019160 0.038320 0.076641\n";
constexpr char kMsa311Odrs[] =
        "1.000000 1.950000 3.900000 7.810000 15.630000 31.250000 62.500000 125.000000 "
        "250.000000 500.000000 1000.000000\n";
constexpr char kMsa311ScanType[] = "le:s12/16>>4\n";
// The P30's mount matrix, as the IIO core prints it.
constexpr char kP30MountMatrix[] = "1, 0, 0; 0, -1, 0; 0, 0, -1\n";

TEST(IioUtilsTest, ParsesMountMatrix) {
    auto matrix = parseMountMatrix(kP30MountMatrix);
    ASSERT_TRUE(matrix);
    EXPECT_EQ(*matrix, (Matrix3{1, 0, 0, 0, -1, 0, 0, 0, -1}));

    matrix = parseMountMatrix("0, 0.5, -0.866025; 1, 0, 0; 0, -0.866025, -0.5");
    ASSERT_TRUE(matrix);
    EXPECT_FLOAT_EQ((*matrix)[2], -0.866025f);
}

TEST(IioUtilsTest, RejectsBadMountMatrix) {
    EXPECT_FALSE(parseMountMatrix(""));
    EXPECT_FALSE(parseMountMatrix("1, 0, 0; 0, 1, 0"));
    EXPECT_FALSE(parseMountMatrix("1, 0, 0; 0, 1, 0; 0, 0, 1;"));
    EXPECT_FALSE(parseMountMatrix("1, 0; 0, 1, 0; 0, 0, 1"));
    EXPECT_FALSE(parseMountMatrix("1, 0, 0, 0; 0, 1, 0; 0, 0, 1"));
    EXPECT_FALSE(parseMountMatrix("1, 0, x; 0, 1, 0; 0, 0, 1"));
    EXPECT_FALSE(parseMountMatrix("1, 0, ; 0, 1, 0; 0, 0, 1"));
}

TEST(IioUtilsTest, AppliesMountMatrix) {
    // Lying flat, screen up: the MSA311 faces the back of the P30 and reads
    // -1 g on its own Z axis; the device frame must read +1 g on Z.
    auto matrix = parseMountMatrix(kP30MountMatrix);
    ASSERT_TRUE(matrix);
    auto flat = applyMountMatrix(*matrix, {0, 0, -9.81f});
    EXPECT_FLOAT_EQ(flat[0], 0);
    EXPECT_FLOAT_EQ(flat[1], 0);
    EXPECT_FLOAT_EQ(flat[2], 9.81f);

    // Upright in portrait: the chip's Y axis points down.
    auto upright = applyMountMatrix(*matrix, {0, -9.81f, 0});
    EXPECT_FLOAT_EQ(upright[1], 9.81f);

    // Rotated onto its left edge (landscape): X is the same on both.
    auto landscape = applyMountMatrix(*matrix, {9.81f, 0, 0});
    EXPECT_FLOAT_EQ(landscape[0], 9.81f);

    auto same = applyMountMatrix(kIdentity, {1, 2, 3});
    EXPECT_EQ(same, (std::array<float, 3>{1, 2, 3}));

    // A permutation: device X is chip Y, device Y is chip X.
    auto swapped = applyMountMatrix({0, 1, 0, 1, 0, 0, 0, 0, -1}, {1, 2, 3});
    EXPECT_EQ(swapped, (std::array<float, 3>{2, 1, -3}));
}

TEST(IioUtilsTest, ParsesValueList) {
    auto scales = parseValueList(kMsa311Scales);
    ASSERT_TRUE(scales);
    EXPECT_EQ(*scales, (std::vector<double>{0.00958, 0.01916, 0.03832, 0.076641}));

    auto empty = parseValueList("\n");
    ASSERT_TRUE(empty);
    EXPECT_TRUE(empty->empty());

    EXPECT_FALSE(parseValueList("0.1 [0.2 0.3]"));
}

TEST(IioUtilsTest, ParsesScanType) {
    auto type = parseScanType(kMsa311ScanType);
    ASSERT_TRUE(type);
    EXPECT_FALSE(type->bigEndian);
    EXPECT_TRUE(type->isSigned);
    EXPECT_EQ(type->realBits, 12u);
    EXPECT_EQ(type->storageBits, 16u);
    EXPECT_EQ(type->shift, 4u);

    type = parseScanType("be:u16/16>>0");
    ASSERT_TRUE(type);
    EXPECT_TRUE(type->bigEndian);
    EXPECT_FALSE(type->isSigned);

    EXPECT_FALSE(parseScanType("le:s12/16"));
    EXPECT_FALSE(parseScanType("le:s16/12>>0"));
    EXPECT_FALSE(parseScanType("le:s12/16>>8"));
    EXPECT_FALSE(parseScanType("xe:s12/16>>4"));
    EXPECT_FALSE(parseScanType("le:s12/16>>4 trailing"));
}

TEST(IioUtilsTest, PicksScale) {
    auto scales = parseValueList(kMsa311Scales);
    ASSERT_TRUE(scales);

    // 4 g: the 0.019160 m/s^2 step, 2048 of which make 39.24 m/s^2, just
    // over 4 g although the driver rounds the step down.
    auto scale = pickScale(*scales, 12, 4 * kStandardGravity);
    ASSERT_TRUE(scale);
    EXPECT_DOUBLE_EQ(*scale, 0.01916);
    EXPECT_GE(*scale * 2048, 4 * 9.80);

    scale = pickScale(*scales, 12, 2 * kStandardGravity);
    ASSERT_TRUE(scale);
    EXPECT_DOUBLE_EQ(*scale, 0.00958);

    scale = pickScale(*scales, 12, 9 * kStandardGravity);
    ASSERT_TRUE(scale);
    EXPECT_DOUBLE_EQ(*scale, 0.076641);

    EXPECT_FALSE(pickScale(*scales, 12, 17 * kStandardGravity));
    EXPECT_FALSE(pickScale({}, 12, 4 * kStandardGravity));
    EXPECT_FALSE(pickScale(*scales, 0, 4 * kStandardGravity));
}

TEST(IioUtilsTest, OrdersSamplingFrequencies) {
    auto odrs = parseValueList(kMsa311Odrs);
    ASSERT_TRUE(odrs);

    // 200 Hz (the fastest offered): 250 Hz first.
    auto candidates = odrCandidates(*odrs, 200);
    ASSERT_EQ(candidates.size(), odrs->size());
    EXPECT_EQ(candidates[0], 250);
    EXPECT_EQ(candidates[1], 500);
    EXPECT_EQ(candidates[2], 1000);
    EXPECT_EQ(candidates[3], 125);
    EXPECT_EQ(candidates.back(), 1);

    // SENSOR_DELAY_UI, 66.667 ms: 15 Hz, read at 15.63 Hz.
    EXPECT_EQ(odrCandidates(*odrs, 1e9 / 66'667'000)[0], 15.63);

    // SENSOR_DELAY_GAME, 20 ms: exactly 50 Hz is not offered; 62.5 Hz.
    EXPECT_EQ(odrCandidates(*odrs, 50)[0], 62.5);

    // An exact match is taken.
    EXPECT_EQ(odrCandidates(*odrs, 125)[0], 125);

    // 1 Hz: 1 Hz first; the caller falls through to 1.95 and 3.9 Hz when
    // the chip refuses the slow rates in normal mode.
    candidates = odrCandidates(*odrs, 1);
    EXPECT_EQ(candidates[0], 1);
    EXPECT_EQ(candidates[1], 1.95);
    EXPECT_EQ(candidates[2], 3.9);

    // Faster than any: the fastest, then slower ones.
    candidates = odrCandidates(*odrs, 2000);
    EXPECT_EQ(candidates[0], 1000);
    EXPECT_EQ(candidates[1], 500);
}

TEST(IioUtilsTest, FormatsValues) {
    EXPECT_EQ(formatIioValue(0.01916), "0.019160");
    EXPECT_EQ(formatIioValue(62.5), "62.500000");
    EXPECT_EQ(formatIioValue(1000), "1000.000000");
}

}  // namespace
}  // namespace android::hardware::sensors::p30
