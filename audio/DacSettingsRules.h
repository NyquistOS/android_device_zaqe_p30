/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <optional>
#include <string>
#include <vector>

#include <aidl/vendor/nyquist/hardware/audio/dac/DacSettings.h>
#include <aidl/vendor/nyquist/hardware/audio/dac/Preset.h>

namespace aidl::android::hardware::audio::core::p30 {

// What IDac accepts, and the presets it ships with.

// Why 'settings' cannot be applied, or nothing if it can: every value in
// its range (DacSettings, CustomFilter), the custom filter complete and
// not all zero (which is silence, and what the driver holds when none is
// loaded), and present with FilterShape::CUSTOM.
std::optional<std::string> validateDacSettings(
        const ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings& settings);

// Why 'name' cannot name a preset, or nothing: 1 to MAX_PRESET_NAME_LENGTH
// code points of valid UTF-8, no control characters, not only spaces.
std::optional<std::string> validatePresetName(const std::string& name);

// Whether the DACs sound the same with 'a' and 'b': all settings equal, the
// custom filter only counting when it is selected.
bool sameSound(const ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings& a,
               const ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings& b);

// The settings a preset keeps: the custom filter only with CUSTOM.
::aidl::vendor::nyquist::hardware::audio::dac::DacSettings presetSettings(
        ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings settings);

// The built-in presets, in the order IDac lists them. Their levels are
// those of the original firmware's three states (initial, "Low gain",
// "High gain"); their THD compensation is off with C2 = C3 = 0, as the
// datasheet advises for a system that has not been measured: the
// original firmware's tuned coefficients are not reproduced.
const std::vector<::aidl::vendor::nyquist::hardware::audio::dac::Preset>& builtInPresets();

}  // namespace aidl::android::hardware::audio::core::p30
