/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_MicStore"

#include <memory>

#include <android-base/logging.h>
#include <android/binder_enums.h>
#include <json/json.h>

#include "MicStore.h"

using ::aidl::vendor::nyquist::hardware::audio::mic::HighPassFilter;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicBiasVoltage;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicPreference;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicSettings;

namespace aidl::android::hardware::audio::core::p30 {

namespace {

constexpr int kFormatVersion = 1;

template <typename E>
bool isKnown(E value) {
    for (E candidate : ::ndk::enum_range<E>()) {
        if (candidate == value) return true;
    }
    return false;
}

template <typename E>
bool enumFromJson(const Json::Value& object, const char* key, E* value, std::string* error) {
    const Json::Value& member = object[key];
    if (member.isNull()) return true;
    if (member.isString()) {
        for (E candidate : ::ndk::enum_range<E>()) {
            if (toString(candidate) == member.asString()) {
                *value = candidate;
                return true;
            }
        }
    }
    *error = std::string("\"") + key + "\" is not a known value";
    return false;
}

}  // namespace

std::optional<std::string> validateMicSettings(const MicSettings& s) {
    if (s.gainDb < MicSettings::GAIN_MIN_DB || s.gainDb > MicSettings::GAIN_MAX_DB ||
        (s.gainDb - MicSettings::GAIN_MIN_DB) % MicSettings::GAIN_STEP_DB != 0) {
        return "gainDb " + std::to_string(s.gainDb) + " is not a step of " +
               std::to_string(MicSettings::GAIN_STEP_DB) + " dB from " +
               std::to_string(MicSettings::GAIN_MIN_DB) + " to " +
               std::to_string(MicSettings::GAIN_MAX_DB) + " dB";
    }
    if (!isKnown(s.highPassFilter)) return "unknown highPassFilter";
    if (!isKnown(s.builtInMicBias)) return "unknown builtInMicBias";
    if (!isKnown(s.preference)) return "unknown preference";
    return std::nullopt;
}

std::string micSettingsToJson(const MicSettings& s) {
    Json::Value settings(Json::objectValue);
    settings["gainDb"] = s.gainDb;
    settings["highPassFilter"] = toString(s.highPassFilter);
    settings["builtInMicBias"] = toString(s.builtInMicBias);
    settings["preference"] = toString(s.preference);
    Json::Value root(Json::objectValue);
    root["version"] = kFormatVersion;
    root["settings"] = settings;
    Json::StreamWriterBuilder builder;
    builder["indentation"] = "  ";
    return Json::writeString(builder, root) + "\n";
}

bool micSettingsFromJson(const std::string& json, MicSettings* settings, std::string* error) {
    Json::Value root;
    Json::CharReaderBuilder builder;
    builder["collectComments"] = false;
    builder["failIfExtra"] = true;
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    std::string parseError;
    if (!reader->parse(json.data(), json.data() + json.size(), &root, &parseError)) {
        *error = "malformed JSON: " + parseError;
        return false;
    }
    if (!root.isObject()) {
        *error = "not a JSON object";
        return false;
    }
    if (!root["version"].isInt() || root["version"].asInt() < 1) {
        *error = "no valid \"version\"";
        return false;
    }
    // A later version keeps the fields of this one: read what is known.
    const Json::Value& object = root["settings"];
    if (!object.isObject()) {
        *error = "\"settings\" is not an object";
        return false;
    }
    MicSettings s;
    if (const Json::Value& gain = object["gainDb"]; !gain.isNull()) {
        if (!gain.isInt()) {
            *error = "\"gainDb\" is not a 32-bit integer";
            return false;
        }
        s.gainDb = gain.asInt();
    }
    if (!enumFromJson(object, "highPassFilter", &s.highPassFilter, error) ||
        !enumFromJson(object, "builtInMicBias", &s.builtInMicBias, error) ||
        !enumFromJson(object, "preference", &s.preference, error)) {
        return false;
    }
    if (auto invalid = validateMicSettings(s)) {
        *error = *invalid;
        return false;
    }
    *settings = s;
    return true;
}

MicSettings MicStore::load() const {
    MicSettings settings;
    const bool loaded = mFile.load([&](const std::string& text, std::string* error) {
        return micSettingsFromJson(text, &settings, error);
    });
    return loaded ? settings : MicSettings{};
}

bool MicStore::save(const MicSettings& settings) const {
    return mFile.save(micSettingsToJson(settings));
}

}  // namespace aidl::android::hardware::audio::core::p30
