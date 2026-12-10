/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <algorithm>
#include <cstdint>

#include <aidl/vendor/nyquist/hardware/audio/dac/IDac.h>
#include <android/binder_enums.h>

#include "DacSettingsRules.h"

using ::aidl::vendor::nyquist::hardware::audio::dac::CustomFilter;
using ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings;
using ::aidl::vendor::nyquist::hardware::audio::dac::FilterShape;
using ::aidl::vendor::nyquist::hardware::audio::dac::IDac;
using ::aidl::vendor::nyquist::hardware::audio::dac::Preset;

namespace aidl::android::hardware::audio::core::p30 {

namespace {

std::string rangeError(const char* field, int min, int max) {
    return std::string(field) + " must be in [" + std::to_string(min) + ", " +
           std::to_string(max) + "]";
}

template <typename E>
bool isEnumValue(E value) {
    const auto values = ::ndk::enum_range<E>();
    return std::find(values.begin(), values.end(), value) != values.end();
}

std::optional<std::string> validateStage(const char* stage, const std::vector<int32_t>& stageCoeffs,
                                         size_t length) {
    if (stageCoeffs.size() != length) {
        return std::string(stage) + " needs " + std::to_string(length) + " coefficients, not " +
               std::to_string(stageCoeffs.size());
    }
    for (size_t i = 0; i < stageCoeffs.size(); ++i) {
        if (stageCoeffs[i] < CustomFilter::COEFFICIENT_MIN ||
            stageCoeffs[i] > CustomFilter::COEFFICIENT_MAX) {
            return std::string(stage) + " coefficient " + std::to_string(i) + " is not a " +
                   "signed 24-bit value";
        }
    }
    if (std::all_of(stageCoeffs.begin(), stageCoeffs.end(), [](int32_t c) { return c == 0; })) {
        return std::string(stage) + " is all zero: the filter would be silent";
    }
    return std::nullopt;
}

// Decodes one code point of UTF-8 at 'i', advancing 'i'; false if invalid
// (overlong forms, surrogates and values above U+10FFFF included).
bool nextCodePoint(const std::string& s, size_t* i, char32_t* cp) {
    const auto byte = [&](size_t k) { return static_cast<unsigned char>(s[k]); };
    const unsigned char b0 = byte(*i);
    size_t length;
    char32_t value;
    if (b0 < 0x80) {
        length = 1;
        value = b0;
    } else if ((b0 & 0xe0) == 0xc0) {
        length = 2;
        value = b0 & 0x1f;
    } else if ((b0 & 0xf0) == 0xe0) {
        length = 3;
        value = b0 & 0x0f;
    } else if ((b0 & 0xf8) == 0xf0) {
        length = 4;
        value = b0 & 0x07;
    } else {
        return false;
    }
    if (*i + length > s.size()) return false;
    for (size_t k = 1; k < length; ++k) {
        if ((byte(*i + k) & 0xc0) != 0x80) return false;
        value = (value << 6) | (byte(*i + k) & 0x3f);
    }
    static constexpr char32_t kMinForLength[] = {0, 0, 0x80, 0x800, 0x10000};
    if (value < kMinForLength[length] || value > 0x10ffff ||
        (value >= 0xd800 && value <= 0xdfff)) {
        return false;
    }
    *i += length;
    *cp = value;
    return true;
}

Preset builtIn(const char* id, const char* name, int32_t masterTrim) {
    Preset preset;
    preset.id = id;
    preset.name = name;
    preset.builtIn = true;
    preset.settings.masterTrim = masterTrim;
    return preset;
}

}  // namespace

std::optional<std::string> validateDacSettings(const DacSettings& s) {
    if (s.masterTrim < 0) return rangeError("masterTrim", 0, DacSettings::MASTER_TRIM_MAX);
    if (s.leftLevel < 0 || s.leftLevel > DacSettings::LEVEL_MAX) {
        return rangeError("leftLevel", 0, DacSettings::LEVEL_MAX);
    }
    if (s.rightLevel < 0 || s.rightLevel > DacSettings::LEVEL_MAX) {
        return rangeError("rightLevel", 0, DacSettings::LEVEL_MAX);
    }
    if (!isEnumValue(s.filterShape)) return "filterShape is not a FilterShape";
    if (s.customFilter.has_value()) {
        if (!isEnumValue(s.customFilter->stage2Symmetry)) {
            return "customFilter.stage2Symmetry is not a Stage2Symmetry";
        }
        if (auto error = validateStage("customFilter.stage1", s.customFilter->stage1,
                                       CustomFilter::STAGE1_LENGTH)) {
            return error;
        }
        if (auto error = validateStage("customFilter.stage2", s.customFilter->stage2,
                                       CustomFilter::STAGE2_LENGTH)) {
            return error;
        }
    } else if (s.filterShape == FilterShape::CUSTOM) {
        return "filterShape CUSTOM needs customFilter";
    }
    if (!isEnumValue(s.iirBandwidth)) return "iirBandwidth is not an IirBandwidth";
    if (!isEnumValue(s.deemphasis)) return "deemphasis is not a Deemphasis";
    if (s.dpllBandwidth < 0 || s.dpllBandwidth > DacSettings::DPLL_BANDWIDTH_MAX) {
        return rangeError("dpllBandwidth", 0, DacSettings::DPLL_BANDWIDTH_MAX);
    }
    if (s.dpllLockSpeed < 0 || s.dpllLockSpeed > DacSettings::DPLL_LOCK_SPEED_MAX) {
        return rangeError("dpllLockSpeed", 0, DacSettings::DPLL_LOCK_SPEED_MAX);
    }
    if (s.thdC2 < DacSettings::THD_COEFFICIENT_MIN || s.thdC2 > DacSettings::THD_COEFFICIENT_MAX) {
        return rangeError("thdC2", DacSettings::THD_COEFFICIENT_MIN,
                          DacSettings::THD_COEFFICIENT_MAX);
    }
    if (s.thdC3 < DacSettings::THD_COEFFICIENT_MIN || s.thdC3 > DacSettings::THD_COEFFICIENT_MAX) {
        return rangeError("thdC3", DacSettings::THD_COEFFICIENT_MIN,
                          DacSettings::THD_COEFFICIENT_MAX);
    }
    if (s.automuteTime < 0 || s.automuteTime > DacSettings::AUTOMUTE_TIME_MAX) {
        return rangeError("automuteTime", 0, DacSettings::AUTOMUTE_TIME_MAX);
    }
    if (s.automuteLevelDb < DacSettings::AUTOMUTE_LEVEL_MIN_DB ||
        s.automuteLevelDb > DacSettings::AUTOMUTE_LEVEL_MAX_DB) {
        return rangeError("automuteLevelDb", DacSettings::AUTOMUTE_LEVEL_MIN_DB,
                          DacSettings::AUTOMUTE_LEVEL_MAX_DB);
    }
    if (s.volumeRampRate < 0 || s.volumeRampRate > DacSettings::VOLUME_RAMP_RATE_MAX) {
        return rangeError("volumeRampRate", 0, DacSettings::VOLUME_RAMP_RATE_MAX);
    }
    if (s.softStartTime < 0 || s.softStartTime > DacSettings::SOFT_START_TIME_MAX) {
        return rangeError("softStartTime", 0, DacSettings::SOFT_START_TIME_MAX);
    }
    if (!isEnumValue(s.oscillatorBias)) return "oscillatorBias is not an OscillatorBias";
    return std::nullopt;
}

std::optional<std::string> validatePresetName(const std::string& name) {
    size_t i = 0;
    size_t codePoints = 0;
    bool printable = false;
    while (i < name.size()) {
        char32_t cp;
        if (!nextCodePoint(name, &i, &cp)) return "the name is not valid UTF-8";
        if (cp < 0x20 || (cp >= 0x7f && cp < 0xa0) || cp == 0x2028 || cp == 0x2029) {
            return "the name has a control character";
        }
        if (cp != ' ') printable = true;
        ++codePoints;
    }
    if (!printable) return "the name is empty";
    if (codePoints > static_cast<size_t>(IDac::MAX_PRESET_NAME_LENGTH)) {
        return "the name is longer than " + std::to_string(IDac::MAX_PRESET_NAME_LENGTH) +
               " characters";
    }
    return std::nullopt;
}

bool sameSound(const DacSettings& a, const DacSettings& b) {
    return presetSettings(a) == presetSettings(b);
}

DacSettings presetSettings(DacSettings settings) {
    if (settings.filterShape != FilterShape::CUSTOM) settings.customFilter.reset();
    return settings;
}

const std::vector<Preset>& builtInPresets() {
    static const std::vector<Preset> kPresets = {
            // 0 dBFS: the trim the chip resets to.
            builtIn(IDac::PRESET_REFERENCE, "Reference", DacSettings::MASTER_TRIM_MAX),
            // Half amplitude, 20 * log10(0x3fffffff / 0x7fffffff) = -6.02 dB.
            builtIn(IDac::PRESET_LOW_GAIN, "Low gain", 0x3fffffff),
            // 20 * log10(0x79ffffff / 0x7fffffff) = -0.42 dB.
            builtIn(IDac::PRESET_HIGH_GAIN, "High gain", 0x79ffffff),
    };
    return kPresets;
}

}  // namespace aidl::android::hardware::audio::core::p30
