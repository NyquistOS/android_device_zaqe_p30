/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <aidl/vendor/nyquist/hardware/audio/dac/DacSettings.h>
#include <aidl/vendor/nyquist/hardware/audio/dac/Preset.h>

#include "StoreFile.h"

namespace aidl::android::hardware::audio::core::p30 {

// The kernel's power-down delay of a DAI link (snd_soc_core pmdown_time).
constexpr int32_t kDefaultIdlePowerDownMs = 5000;

// What IDac keeps across restarts of the HAL and reboots.
struct DacState {
    // The settings last applied, the loaded custom filter included.
    ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings settings;
    int32_t idlePowerDownMs = kDefaultIdlePowerDownMs;
    // The user's presets, in order (built-in presets are not stored).
    std::vector<::aidl::vendor::nyquist::hardware::audio::dac::Preset> userPresets;

    bool operator==(const DacState&) const = default;
};

// The state as JSON, and back. Settings use the field names of DacSettings
// and the enumerators' names; a field that is missing takes its default, so
// that a later version of the HAL can read what an earlier one wrote.
// Parsing fails on malformed JSON, wrong types and out-of-range settings;
// presets that are invalid on their own (name, id, settings, duplicates)
// are dropped with a message in 'warnings'.
std::string dacStateToJson(const DacState& state);
bool dacStateFromJson(const std::string& json, DacState* state, std::string* error,
                      std::vector<std::string>* warnings = nullptr);

// The state in a StoreFile.
class DacStore {
  public:
    explicit DacStore(std::string path) : mFile(std::move(path), kMaxFileSize) {}

    // The stored state, or the defaults if there is none. A file that
    // cannot be read is kept next to it with the suffix ".bad" for
    // inspection, and the defaults are returned.
    DacState load() const;
    bool save(const DacState& state) const;

    const std::string& path() const { return mFile.path(); }

  private:
    // Bigger than any state the HAL writes (64 presets with custom filters
    // are about 300 KiB).
    static constexpr size_t kMaxFileSize = 4 << 20;

    const StoreFile mFile;
};

}  // namespace aidl::android::hardware::audio::core::p30
