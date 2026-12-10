/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace android::hardware::sensors::p30 {

// Standard gravity, as Android's SensorManager.GRAVITY_EARTH.
inline constexpr double kStandardGravity = 9.80665;

// A 3x3 matrix in row-major order.
using Matrix3 = std::array<float, 9>;

inline constexpr Matrix3 kIdentity = {1, 0, 0, 0, 1, 0, 0, 0, 1};

// Layout of one channel's samples, from scan_elements/<channel>_type,
// e.g. "le:s12/16>>4".
struct ScanType {
    bool bigEndian;
    bool isSigned;
    unsigned realBits;
    unsigned storageBits;
    unsigned shift;
};

// Parses an IIO mount matrix ("1, 0, 0; 0, -1, 0; 0, 0, -1"). Returns
// nothing unless there are exactly nine numbers in three rows.
std::optional<Matrix3> parseMountMatrix(const std::string& text);

// Parses a space separated list of IIO values ("0.009580 0.019160"),
// e.g. <attribute>_available. Returns nothing if any item is not a number.
std::optional<std::vector<double>> parseValueList(const std::string& text);

// Parses a scan type ("le:s12/16>>4").
std::optional<ScanType> parseScanType(const std::string& text);

// Rotates a sensor sample into the device frame: out = matrix * in.
std::array<float, 3> applyMountMatrix(const Matrix3& matrix, const std::array<float, 3>& in);

// The smallest scale (in units per LSB) whose full scale covers |range|,
// given the number of value bits of a signed channel. Nothing if none does.
std::optional<double> pickScale(const std::vector<double>& scales, unsigned realBits,
                                double range);

// The sampling frequencies to try, best first, for sampling at rateHz:
// every available frequency at or above rateHz in increasing order, so that
// each sample read is a fresh one, then the lower ones in decreasing order
// as a fallback.
std::vector<double> odrCandidates(const std::vector<double>& available, double rateHz);

// Formats a value for writing to an IIO attribute ("62.500000").
std::string formatIioValue(double value);

}  // namespace android::hardware::sensors::p30
