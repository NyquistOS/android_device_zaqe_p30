/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_DacStore"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <memory>
#include <set>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/unique_fd.h>
#include <aidl/vendor/nyquist/hardware/audio/dac/IDac.h>
#include <android/binder_enums.h>
#include <json/json.h>

#include "DacSettingsRules.h"
#include "DacStore.h"

using ::aidl::vendor::nyquist::hardware::audio::dac::CustomFilter;
using ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings;
using ::aidl::vendor::nyquist::hardware::audio::dac::Deemphasis;
using ::aidl::vendor::nyquist::hardware::audio::dac::FilterShape;
using ::aidl::vendor::nyquist::hardware::audio::dac::IDac;
using ::aidl::vendor::nyquist::hardware::audio::dac::IirBandwidth;
using ::aidl::vendor::nyquist::hardware::audio::dac::OscillatorBias;
using ::aidl::vendor::nyquist::hardware::audio::dac::Preset;
using ::aidl::vendor::nyquist::hardware::audio::dac::Stage2Symmetry;

namespace aidl::android::hardware::audio::core::p30 {

namespace {

constexpr int kFormatVersion = 1;
// Bigger than any state the HAL writes (64 presets with custom filters
// are about 300 KiB): a guard against a runaway file, not a limit.
constexpr off_t kMaxFileSize = 4 << 20;
// Ids the HAL makes up for user presets (see DacService).
constexpr size_t kUserIdLength = 34;  // "u-" and 32 hex digits

template <typename E>
Json::Value enumToJson(E value) {
    return Json::Value(toString(value));
}

Json::Value intsToJson(const std::vector<int32_t>& values) {
    Json::Value array(Json::arrayValue);
    for (int32_t value : values) array.append(value);
    return array;
}

Json::Value settingsToJson(const DacSettings& s) {
    Json::Value json(Json::objectValue);
    json["masterTrim"] = s.masterTrim;
    json["leftLevel"] = s.leftLevel;
    json["rightLevel"] = s.rightLevel;
    json["filterShape"] = enumToJson(s.filterShape);
    if (s.customFilter.has_value()) {
        Json::Value filter(Json::objectValue);
        filter["stage1"] = intsToJson(s.customFilter->stage1);
        filter["stage2"] = intsToJson(s.customFilter->stage2);
        filter["stage2Symmetry"] = enumToJson(s.customFilter->stage2Symmetry);
        json["customFilter"] = filter;
    }
    json["iirBandwidth"] = enumToJson(s.iirBandwidth);
    json["deemphasis"] = enumToJson(s.deemphasis);
    json["dpllBandwidth"] = s.dpllBandwidth;
    json["dpllLockSpeed"] = s.dpllLockSpeed;
    json["muteOnUnlock"] = s.muteOnUnlock;
    json["groundOnUnlock"] = s.groundOnUnlock;
    json["thdCompensation"] = s.thdCompensation;
    json["thdC2"] = s.thdC2;
    json["thdC3"] = s.thdC3;
    json["automuteTime"] = s.automuteTime;
    json["automuteLevelDb"] = s.automuteLevelDb;
    json["automuteRamp"] = s.automuteRamp;
    json["volumeRampRate"] = s.volumeRampRate;
    json["softStartTime"] = s.softStartTime;
    json["polarityInvert"] = s.polarityInvert;
    json["oscillatorBias"] = enumToJson(s.oscillatorBias);
    return json;
}

// Reads members of an object, leaving the target alone when a member is
// missing and failing on the first one of the wrong type.
class ObjectReader {
  public:
    ObjectReader(const Json::Value& object, std::string where, std::string* error)
        : mObject(object), mWhere(std::move(where)), mError(error) {}

    bool isObject() {
        if (mObject.isObject()) return true;
        return fail("", "is not an object");
    }
    bool integer(const char* key, int32_t* value) {
        const Json::Value& member = mObject[key];
        if (member.isNull()) return true;
        if (!member.isInt()) return fail(key, "is not a 32-bit integer");
        *value = member.asInt();
        return true;
    }
    bool boolean(const char* key, bool* value) {
        const Json::Value& member = mObject[key];
        if (member.isNull()) return true;
        if (!member.isBool()) return fail(key, "is not a boolean");
        *value = member.asBool();
        return true;
    }
    template <typename E>
    bool enumerator(const char* key, E* value) {
        const Json::Value& member = mObject[key];
        if (member.isNull()) return true;
        if (member.isString()) {
            for (E candidate : ::ndk::enum_range<E>()) {
                if (toString(candidate) == member.asString()) {
                    *value = candidate;
                    return true;
                }
            }
        }
        return fail(key, "is not a known value");
    }
    bool integers(const char* key, std::vector<int32_t>* values) {
        const Json::Value& member = mObject[key];
        if (!member.isArray()) return fail(key, "is not an array");
        values->clear();
        for (const Json::Value& element : member) {
            if (!element.isInt()) return fail(key, "has an element that is not an integer");
            values->push_back(element.asInt());
        }
        return true;
    }

  private:
    bool fail(const char* key, const char* what) {
        if (mError != nullptr) {
            *mError = mWhere + (*key != '\0' ? "." : "") + key + " " + what;
        }
        return false;
    }

    const Json::Value& mObject;
    const std::string mWhere;
    std::string* mError;
};

bool settingsFromJson(const Json::Value& json, const std::string& where, DacSettings* settings,
                      std::string* error) {
    DacSettings s;
    ObjectReader r(json, where, error);
    if (!r.isObject() || !r.integer("masterTrim", &s.masterTrim) ||
        !r.integer("leftLevel", &s.leftLevel) || !r.integer("rightLevel", &s.rightLevel) ||
        !r.enumerator("filterShape", &s.filterShape) ||
        !r.enumerator("iirBandwidth", &s.iirBandwidth) ||
        !r.enumerator("deemphasis", &s.deemphasis) ||
        !r.integer("dpllBandwidth", &s.dpllBandwidth) ||
        !r.integer("dpllLockSpeed", &s.dpllLockSpeed) ||
        !r.boolean("muteOnUnlock", &s.muteOnUnlock) ||
        !r.boolean("groundOnUnlock", &s.groundOnUnlock) ||
        !r.boolean("thdCompensation", &s.thdCompensation) || !r.integer("thdC2", &s.thdC2) ||
        !r.integer("thdC3", &s.thdC3) || !r.integer("automuteTime", &s.automuteTime) ||
        !r.integer("automuteLevelDb", &s.automuteLevelDb) ||
        !r.boolean("automuteRamp", &s.automuteRamp) ||
        !r.integer("volumeRampRate", &s.volumeRampRate) ||
        !r.integer("softStartTime", &s.softStartTime) ||
        !r.boolean("polarityInvert", &s.polarityInvert) ||
        !r.enumerator("oscillatorBias", &s.oscillatorBias)) {
        return false;
    }
    if (const Json::Value& filterJson = json["customFilter"]; !filterJson.isNull()) {
        CustomFilter filter;
        ObjectReader f(filterJson, where + ".customFilter", error);
        if (!f.isObject() || !f.integers("stage1", &filter.stage1) ||
            !f.integers("stage2", &filter.stage2) ||
            !f.enumerator("stage2Symmetry", &filter.stage2Symmetry)) {
            return false;
        }
        s.customFilter = std::move(filter);
    }
    if (auto invalid = validateDacSettings(s)) {
        if (error != nullptr) *error = where + ": " + *invalid;
        return false;
    }
    *settings = std::move(s);
    return true;
}

bool isUserPresetId(const std::string& id) {
    if (id.size() != kUserIdLength || id.compare(0, 2, "u-") != 0) return false;
    return id.find_first_not_of("0123456789abcdef", 2) == std::string::npos;
}

}  // namespace

std::string dacStateToJson(const DacState& state) {
    Json::Value json(Json::objectValue);
    json["version"] = kFormatVersion;
    json["settings"] = settingsToJson(state.settings);
    json["idlePowerDownMs"] = state.idlePowerDownMs;
    Json::Value presets(Json::arrayValue);
    for (const Preset& preset : state.userPresets) {
        Json::Value presetJson(Json::objectValue);
        presetJson["id"] = preset.id;
        presetJson["name"] = preset.name;
        presetJson["settings"] = settingsToJson(preset.settings);
        presets.append(presetJson);
    }
    json["presets"] = presets;
    Json::StreamWriterBuilder builder;
    builder["indentation"] = "  ";
    builder["emitUTF8"] = true;
    return Json::writeString(builder, json) + "\n";
}

bool dacStateFromJson(const std::string& text, DacState* state, std::string* error,
                      std::vector<std::string>* warnings) {
    Json::CharReaderBuilder builder;
    builder["collectComments"] = false;
    builder["allowDroppedNullPlaceholders"] = false;
    builder["failIfExtra"] = true;
    builder["rejectDupKeys"] = true;
    Json::Value json;
    std::string parseErrors;
    const std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    if (!reader->parse(text.data(), text.data() + text.size(), &json, &parseErrors)) {
        if (error != nullptr) *error = "not JSON: " + parseErrors;
        return false;
    }
    if (!json.isObject()) {
        if (error != nullptr) *error = "not a JSON object";
        return false;
    }
    if (!json["version"].isInt() || json["version"].asInt() < 1) {
        if (error != nullptr) *error = "no valid version";
        return false;
    }
    DacState result;
    if (!settingsFromJson(json["settings"], "settings", &result.settings, error)) return false;
    ObjectReader top(json, "", error);
    if (!top.integer("idlePowerDownMs", &result.idlePowerDownMs)) return false;
    if (result.idlePowerDownMs < 0 || result.idlePowerDownMs > IDac::IDLE_POWER_DOWN_MAX_MS) {
        if (warnings != nullptr) {
            warnings->push_back("idlePowerDownMs out of range, using the default");
        }
        result.idlePowerDownMs = kDefaultIdlePowerDownMs;
    }
    const Json::Value& presets = json["presets"];
    if (!presets.isNull() && !presets.isArray()) {
        if (error != nullptr) *error = "presets is not an array";
        return false;
    }
    std::set<std::string> ids, names;
    for (Json::ArrayIndex i = 0; i < presets.size(); ++i) {
        const std::string where = "presets[" + std::to_string(i) + "]";
        const Json::Value& presetJson = presets[i];
        std::string problem;
        Preset preset;
        if (!presetJson.isObject() || !presetJson["id"].isString() ||
            !presetJson["name"].isString()) {
            problem = "is not an object with an id and a name";
        } else if (preset.id = presetJson["id"].asString(); !isUserPresetId(preset.id)) {
            problem = "has an invalid id";
        } else if (preset.name = presetJson["name"].asString();
                   validatePresetName(preset.name).has_value()) {
            problem = "has an invalid name";
        } else if (ids.count(preset.id) != 0) {
            problem = "repeats an id";
        } else if (names.count(preset.name) != 0) {
            problem = "repeats a name";
        } else if (!settingsFromJson(presetJson["settings"], where + ".settings",
                                     &preset.settings, &problem)) {
            // 'problem' says why.
        } else if (result.userPresets.size() >= static_cast<size_t>(IDac::MAX_USER_PRESETS)) {
            problem = "is one preset too many";
        }
        if (!problem.empty()) {
            if (warnings != nullptr) warnings->push_back(where + " dropped: " + problem);
            continue;
        }
        ids.insert(preset.id);
        names.insert(preset.name);
        preset.builtIn = false;
        preset.settings = presetSettings(std::move(preset.settings));
        result.userPresets.push_back(std::move(preset));
    }
    *state = std::move(result);
    return true;
}

DacState DacStore::load() const {
    ::android::base::unique_fd fd(TEMP_FAILURE_RETRY(open(mPath.c_str(), O_RDONLY | O_CLOEXEC)));
    if (fd.get() < 0) {
        if (errno != ENOENT) PLOG(ERROR) << __func__ << ": cannot open " << mPath;
        return {};
    }
    struct stat st;
    std::string text;
    std::string error;
    std::vector<std::string> warnings;
    DacState state;
    if (fstat(fd.get(), &st) != 0 || st.st_size > kMaxFileSize) {
        error = "unreadable or too large";
    } else if (!::android::base::ReadFdToString(fd.get(), &text)) {
        error = std::string("cannot read: ") + strerror(errno);
    } else if (dacStateFromJson(text, &state, &error, &warnings)) {
        for (const auto& warning : warnings) LOG(WARNING) << mPath << ": " << warning;
        return state;
    }
    LOG(ERROR) << __func__ << ": " << mPath << ": " << error << "; starting from the defaults";
    const std::string bad = mPath + ".bad";
    if (rename(mPath.c_str(), bad.c_str()) != 0) {
        PLOG(ERROR) << __func__ << ": cannot keep " << mPath << " as " << bad;
    }
    return {};
}

bool DacStore::save(const DacState& state) const {
    const std::string text = dacStateToJson(state);
    const std::string tmp = mPath + ".tmp";
    ::android::base::unique_fd fd(TEMP_FAILURE_RETRY(
            open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0660)));
    if (fd.get() < 0) {
        PLOG(ERROR) << __func__ << ": cannot create " << tmp;
        return false;
    }
    if (!::android::base::WriteStringToFd(text, fd.get()) || fsync(fd.get()) != 0) {
        PLOG(ERROR) << __func__ << ": cannot write " << tmp;
        unlink(tmp.c_str());
        return false;
    }
    fd.reset();
    if (rename(tmp.c_str(), mPath.c_str()) != 0) {
        PLOG(ERROR) << __func__ << ": cannot replace " << mPath;
        unlink(tmp.c_str());
        return false;
    }
    // Make the rename itself durable.
    const std::string dir = ::android::base::Dirname(mPath);
    ::android::base::unique_fd dirFd(
            TEMP_FAILURE_RETRY(open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)));
    if (dirFd.get() < 0 || fsync(dirFd.get()) != 0) {
        PLOG(WARNING) << __func__ << ": cannot sync " << dir;
    }
    return true;
}

}  // namespace aidl::android::hardware::audio::core::p30
