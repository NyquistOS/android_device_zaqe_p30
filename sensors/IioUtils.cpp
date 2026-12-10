/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "IioUtils.h"

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace android::hardware::sensors::p30 {

namespace {

std::optional<double> parseNumber(const std::string& token) {
    if (token.empty()) return std::nullopt;
    errno = 0;
    char* end = nullptr;
    double value = std::strtod(token.c_str(), &end);
    if (errno != 0 || end != token.c_str() + token.size() || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

std::string trim(const std::string& s) {
    const char* ws = " \t\n";
    size_t begin = s.find_first_not_of(ws);
    if (begin == std::string::npos) return "";
    size_t end = s.find_last_not_of(ws);
    return s.substr(begin, end - begin + 1);
}

std::vector<std::string> split(const std::string& s, char separator) {
    std::vector<std::string> parts;
    std::string part;
    std::istringstream stream(s);
    while (std::getline(stream, part, separator)) parts.push_back(part);
    // getline drops a trailing empty field; keep it so "1;" is rejected.
    if (!s.empty() && s.back() == separator) parts.emplace_back();
    return parts;
}

}  // namespace

std::optional<Matrix3> parseMountMatrix(const std::string& text) {
    std::vector<std::string> rows = split(trim(text), ';');
    if (rows.size() != 3) return std::nullopt;

    Matrix3 matrix;
    size_t i = 0;
    for (const auto& row : rows) {
        std::vector<std::string> items = split(row, ',');
        if (items.size() != 3) return std::nullopt;
        for (const auto& item : items) {
            auto value = parseNumber(trim(item));
            if (!value) return std::nullopt;
            matrix[i++] = static_cast<float>(*value);
        }
    }
    return matrix;
}

std::optional<std::vector<double>> parseValueList(const std::string& text) {
    std::vector<double> values;
    std::istringstream stream(text);
    std::string token;
    while (stream >> token) {
        auto value = parseNumber(token);
        if (!value) return std::nullopt;
        values.push_back(*value);
    }
    return values;
}

std::optional<ScanType> parseScanType(const std::string& text) {
    char endian = 0, sign = 0;
    unsigned realBits = 0, storageBits = 0, shift = 0;
    int consumed = 0;
    std::string t = trim(text);
    if (std::sscanf(t.c_str(), "%ce:%c%u/%u>>%u%n", &endian, &sign, &realBits, &storageBits,
                    &shift, &consumed) != 5 ||
        static_cast<size_t>(consumed) != t.size()) {
        return std::nullopt;
    }
    if ((endian != 'l' && endian != 'b') || (sign != 's' && sign != 'u') || realBits == 0 ||
        storageBits == 0 || storageBits > 64 || realBits + shift > storageBits) {
        return std::nullopt;
    }
    return ScanType{endian == 'b', sign == 's', realBits, storageBits, shift};
}

std::array<float, 3> applyMountMatrix(const Matrix3& m, const std::array<float, 3>& in) {
    return {
            m[0] * in[0] + m[1] * in[1] + m[2] * in[2],
            m[3] * in[0] + m[4] * in[1] + m[5] * in[2],
            m[6] * in[0] + m[7] * in[1] + m[8] * in[2],
    };
}

std::optional<double> pickScale(const std::vector<double>& scales, unsigned realBits,
                                double range) {
    if (realBits < 2 || realBits > 32) return std::nullopt;
    // A signed channel of n bits reaches 2^(n-1) LSB on either side.
    const double halfSpan = std::ldexp(1.0, static_cast<int>(realBits) - 1);
    // Scales are rounded to micro-units; allow for that.
    constexpr double kTolerance = 1e-3;
    std::optional<double> best;
    for (double scale : scales) {
        if (scale <= 0) continue;
        if (scale * halfSpan >= range * (1 - kTolerance) && (!best || scale < *best)) {
            best = scale;
        }
    }
    return best;
}

std::vector<double> odrCandidates(const std::vector<double>& available, double rateHz) {
    std::vector<double> above, below;
    for (double odr : available) {
        if (odr <= 0) continue;
        // Frequencies are rounded to micro-hertz; allow for that.
        (odr >= rateHz * (1 - 1e-6) ? above : below).push_back(odr);
    }
    std::sort(above.begin(), above.end());
    std::sort(below.begin(), below.end(), std::greater<double>());
    above.insert(above.end(), below.begin(), below.end());
    return above;
}

std::string formatIioValue(double value) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.6f", value);
    return buf;
}

}  // namespace android::hardware::sensors::p30
