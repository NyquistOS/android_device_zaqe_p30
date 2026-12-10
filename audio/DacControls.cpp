/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <algorithm>
#include <iterator>
#include <optional>
#include <vector>

#include "DacControls.h"

using ::aidl::vendor::nyquist::hardware::audio::dac::CustomFilter;
using ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings;
using ::aidl::vendor::nyquist::hardware::audio::dac::DacStatus;
using ::aidl::vendor::nyquist::hardware::audio::dac::Deemphasis;
using ::aidl::vendor::nyquist::hardware::audio::dac::FilterShape;
using ::aidl::vendor::nyquist::hardware::audio::dac::IirBandwidth;
using ::aidl::vendor::nyquist::hardware::audio::dac::OscillatorBias;
using ::aidl::vendor::nyquist::hardware::audio::dac::Stage2Symmetry;

namespace aidl::android::hardware::audio::core::p30 {

namespace {

using namespace dac_controls;

// The driver's automute level control counts up from -127 dBFS.
constexpr long kAutomuteLevelOffset = -DacSettings::AUTOMUTE_LEVEL_MIN_DB;

class Writer {
  public:
    Writer(CardMixer& mixer, std::string* error) : mMixer(mixer), mError(error) {}

    bool values(const char* name, std::vector<long> values) {
        if (mMixer.setValues(name, values)) return true;
        return fail(name);
    }
    bool value(const char* name, long value) { return values(name, {value}); }
    bool flag(const char* name, bool on) { return value(name, on ? 1 : 0); }
    template <typename E, size_t N>
    bool item(const char* name, E value, const char* const (&items)[N]) {
        const auto index = static_cast<size_t>(value);
        if (index >= N) return fail(name);
        if (mMixer.setEnum(name, items[index])) return true;
        return fail(name);
    }

  private:
    bool fail(const char* name) {
        if (mError != nullptr) *mError = std::string("cannot set \"") + name + "\"";
        return false;
    }

    CardMixer& mMixer;
    std::string* mError;
};

class Reader {
  public:
    Reader(CardMixer& mixer, std::string* error) : mMixer(mixer), mError(error) {}

    bool values(const char* name, size_t count, std::vector<long>* values) {
        if (mMixer.getValues(name, values) && values->size() == count) return true;
        return fail(name);
    }
    bool value(const char* name, int* value) {
        std::vector<long> values;
        if (!this->values(name, 1, &values)) return false;
        *value = static_cast<int>(values[0]);
        return true;
    }
    bool flag(const char* name, bool* on) {
        int value;
        if (!this->value(name, &value)) return false;
        *on = value != 0;
        return true;
    }
    template <typename E, size_t N>
    bool item(const char* name, E* value, const char* const (&items)[N]) {
        std::string text;
        if (!mMixer.getEnum(name, &text)) return fail(name);
        const auto it = std::find(std::begin(items), std::end(items), text);
        if (it == std::end(items)) return fail(name);
        *value = static_cast<E>(std::distance(std::begin(items), it));
        return true;
    }

  private:
    bool fail(const char* name) {
        if (mError != nullptr) *mError = std::string("cannot read \"") + name + "\"";
        return false;
    }

    CardMixer& mMixer;
    std::string* mError;
};

std::vector<long> toLongs(const std::vector<int32_t>& values, size_t count) {
    std::vector<long> result(count, 0);
    std::copy_n(values.begin(), std::min(count, values.size()), result.begin());
    return result;
}

std::vector<int32_t> toInts(const std::vector<long>& values) {
    return std::vector<int32_t>(values.begin(), values.end());
}

bool writeCustomFilter(Writer& w, const std::optional<CustomFilter>& filter) {
    const Stage2Symmetry symmetry = filter ? filter->stage2Symmetry : Stage2Symmetry::SINE;
    static const std::vector<int32_t> kNone;
    return w.item(kSymmetry, symmetry, kSymmetries) &&
           w.values(kStage1, toLongs(filter ? filter->stage1 : kNone,
                                     CustomFilter::STAGE1_LENGTH)) &&
           w.values(kStage2, toLongs(filter ? filter->stage2 : kNone,
                                     CustomFilter::STAGE2_LENGTH));
}

}  // namespace

bool writeDacSettings(CardMixer& mixer, const DacSettings& s, std::string* error) {
    Writer w(mixer, error);
    const bool custom = s.filterShape == FilterShape::CUSTOM;
    // Leave CUSTOM before its coefficients change, select it after.
    if (!custom && !w.item(kFilterShape, s.filterShape, kFilterShapes)) return false;
    if (!writeCustomFilter(w, s.customFilter)) return false;
    if (custom && !w.item(kFilterShape, s.filterShape, kFilterShapes)) return false;
    return w.item(kIirBandwidth, s.iirBandwidth, kIirBandwidths) &&
           w.item(kDeemphasis, s.deemphasis, kDeemphases) &&
           w.value(kDpllBandwidth, s.dpllBandwidth) &&
           w.value(kDpllLockSpeed, s.dpllLockSpeed) &&
           w.flag(kMuteOnUnlock, s.muteOnUnlock) &&
           w.flag(kGroundOnUnlock, s.groundOnUnlock) &&
           // The coefficients first: the compensation never runs with
           // stale ones.
           w.value(kThdC2, s.thdC2) && w.value(kThdC3, s.thdC3) &&
           w.flag(kThdSwitch, s.thdCompensation) &&
           w.value(kAutomuteTime, s.automuteTime) &&
           w.value(kAutomuteLevel, s.automuteLevelDb + kAutomuteLevelOffset) &&
           w.flag(kAutomuteRamp, s.automuteRamp) &&
           w.value(kVolumeRampRate, s.volumeRampRate) &&
           w.value(kSoftStartTime, s.softStartTime) &&
           w.flag(kPolarityInvert, s.polarityInvert) &&
           w.item(kOscillatorBias, s.oscillatorBias, kOscillatorBiases) &&
           w.value(kMasterTrim, s.masterTrim) &&
           w.values(kBalance, {s.leftLevel, s.rightLevel});
}

bool readDacSettings(CardMixer& mixer, DacSettings* settings, std::string* error) {
    Reader r(mixer, error);
    DacSettings s;
    std::vector<long> balance, stage1, stage2;
    int automuteLevel = 0;
    CustomFilter filter;
    if (!r.value(kMasterTrim, &s.masterTrim) || !r.values(kBalance, 2, &balance) ||
        !r.item(kFilterShape, &s.filterShape, kFilterShapes) ||
        !r.item(kSymmetry, &filter.stage2Symmetry, kSymmetries) ||
        !r.values(kStage1, CustomFilter::STAGE1_LENGTH, &stage1) ||
        !r.values(kStage2, CustomFilter::STAGE2_LENGTH, &stage2) ||
        !r.item(kIirBandwidth, &s.iirBandwidth, kIirBandwidths) ||
        !r.item(kDeemphasis, &s.deemphasis, kDeemphases) ||
        !r.value(kDpllBandwidth, &s.dpllBandwidth) ||
        !r.value(kDpllLockSpeed, &s.dpllLockSpeed) ||
        !r.flag(kMuteOnUnlock, &s.muteOnUnlock) || !r.flag(kGroundOnUnlock, &s.groundOnUnlock) ||
        !r.flag(kThdSwitch, &s.thdCompensation) || !r.value(kThdC2, &s.thdC2) ||
        !r.value(kThdC3, &s.thdC3) || !r.value(kAutomuteTime, &s.automuteTime) ||
        !r.value(kAutomuteLevel, &automuteLevel) || !r.flag(kAutomuteRamp, &s.automuteRamp) ||
        !r.value(kVolumeRampRate, &s.volumeRampRate) ||
        !r.value(kSoftStartTime, &s.softStartTime) ||
        !r.flag(kPolarityInvert, &s.polarityInvert) ||
        !r.item(kOscillatorBias, &s.oscillatorBias, kOscillatorBiases)) {
        return false;
    }
    s.leftLevel = static_cast<int>(balance[0]);
    s.rightLevel = static_cast<int>(balance[1]);
    s.automuteLevelDb = static_cast<int>(automuteLevel - kAutomuteLevelOffset);
    const auto isZero = [](long c) { return c == 0; };
    if (!std::all_of(stage1.begin(), stage1.end(), isZero) ||
        !std::all_of(stage2.begin(), stage2.end(), isZero) ||
        filter.stage2Symmetry != Stage2Symmetry::SINE) {
        filter.stage1 = toInts(stage1);
        filter.stage2 = toInts(stage2);
        s.customFilter = std::move(filter);
    }
    *settings = std::move(s);
    return true;
}

DacStatus readDacStatus(CardMixer& mixer) {
    DacStatus status;
    std::vector<long> values;
    status.leftLocked = mixer.getValues(kLeftLock, &values) && !values.empty() && values[0] != 0;
    status.rightLocked =
            mixer.getValues(kRightLock, &values) && !values.empty() && values[0] != 0;
    if (mixer.getValues(kSampleRate, &values) && !values.empty() && values[0] > 0 &&
        values[0] <= INT32_MAX) {
        status.sampleRateHz = static_cast<int32_t>(values[0]);
    }
    return status;
}

}  // namespace aidl::android::hardware::audio::core::p30
