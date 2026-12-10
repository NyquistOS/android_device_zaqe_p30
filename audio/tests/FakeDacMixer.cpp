/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <algorithm>
#include <iterator>

#include "DacControls.h"
#include "FakeDacMixer.h"

namespace aidl::android::hardware::audio::core::p30 {

using namespace dac_controls;

namespace {

template <size_t N>
std::vector<std::string> items(const char* const (&texts)[N]) {
    return std::vector<std::string>(std::begin(texts), std::end(texts));
}

}  // namespace

FakeDacMixer::FakeDacMixer() {
    constexpr long kCoeffMin = -8388608, kCoeffMax = 8388607;
    mInts = {
            {kMasterTrim, {{0x7fffffff}, 0, 0x7fffffff}},
            {kBalance, {{255, 255}, 0, 255}},
            {kStage1, {std::vector<long>(128, 0), kCoeffMin, kCoeffMax}},
            {kStage2, {std::vector<long>(14, 0), kCoeffMin, kCoeffMax}},
            {kDpllBandwidth, {{5}, 0, 15}},
            {kDpllLockSpeed, {{5}, 0, 15}},
            {kMuteOnUnlock, {{1}, 0, 1}},
            {kGroundOnUnlock, {{0}, 0, 1}},
            {kThdSwitch, {{0}, 0, 1}},
            {kThdC2, {{0}, -32768, 32767}},
            {kThdC3, {{0}, -32768, 32767}},
            {kAutomuteTime, {{0}, 0, 255}},
            {kAutomuteLevel, {{23}, 0, 127}},  // -104 dBFS
            {kAutomuteRamp, {{0}, 0, 1}},
            {kVolumeRampRate, {{5}, 0, 7}},
            {kSoftStartTime, {{10}, 0, 20}},
            {kPolarityInvert, {{0}, 0, 1}},
            {kLeftLock, {{0}, 0, 1, true}},
            {kRightLock, {{0}, 0, 1, true}},
            {kSampleRate, {{0}, 0, 0x7fffffff, true}},
    };
    mEnums = {
            {kFilterShape, {items(kFilterShapes), kFilterShapes[0]}},
            {kSymmetry, {items(kSymmetries), kSymmetries[0]}},
            {kIirBandwidth, {items(kIirBandwidths), kIirBandwidths[0]}},
            {kDeemphasis, {items(kDeemphases), kDeemphases[0]}},
            {kOscillatorBias, {items(kOscillatorBiases), kOscillatorBiases[0]}},
    };
}

bool FakeDacMixer::getValues(const std::string& name, std::vector<long>* values) {
    std::lock_guard guard(mLock);
    const auto it = mInts.find(name);
    if (it == mInts.end() || mFailReads.count(name)) return false;
    *values = it->second.values;
    return true;
}

bool FakeDacMixer::setValues(const std::string& name, const std::vector<long>& values) {
    std::lock_guard guard(mLock);
    const auto it = mInts.find(name);
    if (it == mInts.end() || it->second.readOnly || mFailWrites.count(name)) return false;
    IntControl& ctl = it->second;
    if (values.size() != ctl.values.size()) return false;
    for (long value : values) {
        if (value < ctl.min || value > ctl.max) return false;
    }
    if (name == kStage1) mStageLoaded[0] = true;
    if (name == kStage2) mStageLoaded[1] = true;
    if (ctl.values != values) {
        ctl.values = values;
        mChanges.push_back(name);
    }
    return true;
}

bool FakeDacMixer::getEnum(const std::string& name, std::string* value) {
    std::lock_guard guard(mLock);
    const auto it = mEnums.find(name);
    if (it == mEnums.end() || mFailReads.count(name)) return false;
    *value = it->second.value;
    return true;
}

bool FakeDacMixer::setEnum(const std::string& name, const std::string& value) {
    std::lock_guard guard(mLock);
    const auto it = mEnums.find(name);
    if (it == mEnums.end() || mFailWrites.count(name)) return false;
    EnumControl& ctl = it->second;
    if (std::find(ctl.items.begin(), ctl.items.end(), value) == ctl.items.end()) return false;
    // es9018k2m_filter_put(): -EINVAL until both stages are loaded.
    if (name == kFilterShape && value == "Custom" && !(mStageLoaded[0] && mStageLoaded[1])) {
        return false;
    }
    if (ctl.value != value) {
        ctl.value = value;
        mChanges.push_back(name);
    }
    return true;
}

void FakeDacMixer::failWrites(const std::string& name, bool fail) {
    std::lock_guard guard(mLock);
    if (fail) {
        mFailWrites.insert(name);
    } else {
        mFailWrites.erase(name);
    }
}

void FakeDacMixer::failReads(const std::string& name) {
    std::lock_guard guard(mLock);
    mFailReads.insert(name);
}

void FakeDacMixer::setStatus(bool leftLocked, bool rightLocked, long sampleRate) {
    std::lock_guard guard(mLock);
    mInts[kLeftLock].values = {leftLocked ? 1 : 0};
    mInts[kRightLock].values = {rightLocked ? 1 : 0};
    mInts[kSampleRate].values = {sampleRate};
}

std::vector<std::string> FakeDacMixer::changes() {
    std::lock_guard guard(mLock);
    return mChanges;
}

void FakeDacMixer::clearChanges() {
    std::lock_guard guard(mLock);
    mChanges.clear();
}

}  // namespace aidl::android::hardware::audio::core::p30
