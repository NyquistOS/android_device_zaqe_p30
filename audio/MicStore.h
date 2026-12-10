/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <optional>
#include <string>

#include <aidl/vendor/nyquist/hardware/audio/mic/MicSettings.h>

#include "StoreFile.h"

namespace aidl::android::hardware::audio::core::p30 {

// Why 'settings' are out of range; nullopt if they are valid.
std::optional<std::string> validateMicSettings(
        const ::aidl::vendor::nyquist::hardware::audio::mic::MicSettings& settings);

// The settings as JSON, and back. Fields use the names of MicSettings and
// the enumerators' names; a field that is missing takes its default.
// Parsing fails on malformed JSON, wrong types and invalid settings.
std::string micSettingsToJson(const ::aidl::vendor::nyquist::hardware::audio::mic::MicSettings& s);
bool micSettingsFromJson(const std::string& json,
                         ::aidl::vendor::nyquist::hardware::audio::mic::MicSettings* settings,
                         std::string* error);

// What IMic keeps across restarts of the HAL and reboots, in a StoreFile.
class MicStore {
  public:
    explicit MicStore(std::string path) : mFile(std::move(path), kMaxFileSize) {}

    // The stored settings, or the defaults (see StoreFile::load()).
    ::aidl::vendor::nyquist::hardware::audio::mic::MicSettings load() const;
    bool save(const ::aidl::vendor::nyquist::hardware::audio::mic::MicSettings& settings) const;

    const std::string& path() const { return mFile.path(); }

  private:
    static constexpr size_t kMaxFileSize = 64 << 10;

    const StoreFile mFile;
};

}  // namespace aidl::android::hardware::audio::core::p30
