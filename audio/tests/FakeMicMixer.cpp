/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <algorithm>

#include "FakeMicMixer.h"
#include "MicControls.h"

namespace aidl::android::hardware::audio::core::p30 {

using namespace mic_controls;

FakeMicMixer::FakeMicMixer() {
    mInts[kGain] = {.values = {3, 3}, .min = 0, .max = kGainMaxStep};
    mEnums[kHighPassFilter] = {.items = {std::begin(kHighPassFilters),
                                         std::end(kHighPassFilters)},
                               .value = "35Hz"};
    // The driver also has the 2.7 V test setting.
    mEnums[kBias] = {.items = {"1.7V", "1.8V", "1.9V", "2.0V", "2.1V", "2.5V", "2.6V", "2.7V"},
                     .value = "1.9V"};
    mEnums[kRoute] = {.items = {std::begin(kRoutes), std::end(kRoutes)}, .value = "Automatic"};
    mEnums[kLeftAdc] = {.items = {"Off", "On"}, .value = "Off"};
    mEnums[kRightAdc] = {.items = {"Off", "On"}, .value = "Off"};
}

bool FakeMicMixer::getValues(const std::string& name, std::vector<long>* values) {
    std::lock_guard guard(mLock);
    auto it = mInts.find(name);
    if (it == mInts.end()) return false;
    *values = it->second.values;
    return true;
}

bool FakeMicMixer::setValues(const std::string& name, const std::vector<long>& values) {
    std::lock_guard guard(mLock);
    auto it = mInts.find(name);
    if (it == mInts.end() || mFailWrites.count(name) != 0) return false;
    IntControl& control = it->second;
    if (values.size() != control.values.size()) return false;
    for (long value : values) {
        if (value < control.min || value > control.max) return false;
    }
    if (control.values != values) {
        control.values = values;
        std::string text = name + "=";
        for (size_t i = 0; i < values.size(); ++i) {
            text += (i ? "," : "") + std::to_string(values[i]);
        }
        mChanges.push_back(text);
    }
    return true;
}

bool FakeMicMixer::getEnum(const std::string& name, std::string* value) {
    std::lock_guard guard(mLock);
    auto it = mEnums.find(name);
    if (it == mEnums.end()) return false;
    *value = it->second.value;
    return true;
}

bool FakeMicMixer::setEnum(const std::string& name, const std::string& value) {
    std::lock_guard guard(mLock);
    auto it = mEnums.find(name);
    if (it == mEnums.end() || mFailWrites.count(name) != 0) return false;
    EnumControl& control = it->second;
    if (std::find(control.items.begin(), control.items.end(), value) == control.items.end()) {
        return false;
    }
    if (control.value != value) {
        control.value = value;
        mChanges.push_back(name + "=" + value);
    }
    return true;
}

void FakeMicMixer::failWrites(const std::string& name, bool fail) {
    std::lock_guard guard(mLock);
    if (fail) {
        mFailWrites.insert(name);
    } else {
        mFailWrites.erase(name);
    }
}

void FakeMicMixer::force(const std::string& name, const std::string& item) {
    std::lock_guard guard(mLock);
    mEnums.at(name).value = item;
}

std::string FakeMicMixer::item(const std::string& name) {
    std::lock_guard guard(mLock);
    return mEnums.at(name).value;
}

std::vector<long> FakeMicMixer::values(const std::string& name) {
    std::lock_guard guard(mLock);
    return mInts.at(name).values;
}

std::vector<std::string> FakeMicMixer::changes() {
    std::lock_guard guard(mLock);
    return mChanges;
}

void FakeMicMixer::clearChanges() {
    std::lock_guard guard(mLock);
    mChanges.clear();
}

}  // namespace aidl::android::hardware::audio::core::p30
