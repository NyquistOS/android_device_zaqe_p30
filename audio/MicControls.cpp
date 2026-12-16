/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <iterator>
#include <utility>
#include <vector>

#include "MicControls.h"

using ::aidl::vendor::nyquist::hardware::audio::mic::HighPassFilter;
using ::aidl::vendor::nyquist::hardware::audio::mic::MicBiasVoltage;

namespace aidl::android::hardware::audio::core::p30 {

using namespace mic_controls;

namespace {

bool fail(std::string* error, const char* control, const std::string& what) {
    *error = std::string("\"") + control + "\": " + what;
    return false;
}

bool writeText(CardMixer& mixer, const char* control, const char* item, std::string* error) {
    if (item == nullptr) return fail(error, control, "no item for the setting");
    if (!mixer.setEnum(control, item)) {
        return fail(error, control, std::string("cannot set \"") + item + "\"");
    }
    return true;
}

template <typename E, size_t N>
bool writeItem(CardMixer& mixer, const char* control, const char* const (&items)[N], E value,
               std::string* error) {
    const auto index = static_cast<size_t>(value);
    if (index >= N) return fail(error, control, "no item for " + std::to_string(index));
    return writeText(mixer, control, items[index], error);
}

template <typename E, size_t N>
bool readItem(CardMixer& mixer, const char* control, const char* const (&items)[N], E* value,
              std::string* error) {
    std::string text;
    if (!mixer.getEnum(control, &text)) return fail(error, control, "cannot read");
    for (size_t i = 0; i < N; ++i) {
        if (text == items[i]) {
            *value = static_cast<E>(i);
            return true;
        }
    }
    return fail(error, control, "unknown item \"" + text + "\"");
}

}  // namespace

MicControls::MicControls(std::shared_ptr<CardMixer> mixer, const MicControlNames& names)
    : mMixer(std::move(mixer)), mNames(names) {}

bool MicControls::writeTuning(const MicTuning& tuning, std::string* error) {
    if (tuning.gainDb < 0 || tuning.gainDb % kGainStepDb != 0 ||
        tuning.gainDb / kGainStepDb > kGainMaxStep) {
        return fail(error, mNames.gain, "no step for " + std::to_string(tuning.gainDb) + " dB");
    }
    const long step = tuning.gainDb / kGainStepDb;
    if (!mMixer->setValues(mNames.gain, {step, step})) {
        return fail(error, mNames.gain, "cannot set step " + std::to_string(step));
    }
    return writeItem(*mMixer, mNames.highPassFilter, kHighPassFilters, tuning.highPassFilter,
                     error);
}

bool MicControls::readTuning(MicTuning* tuning, std::string* error) {
    std::vector<long> steps;
    if (!mMixer->getValues(mNames.gain, &steps) || steps.empty()) {
        return fail(error, mNames.gain, "cannot read");
    }
    if (steps[0] < 0 || steps[0] > kGainMaxStep) {
        return fail(error, mNames.gain, "step " + std::to_string(steps[0]) + " out of range");
    }
    tuning->gainDb = static_cast<int>(steps[0]) * kGainStepDb;
    return readItem(*mMixer, mNames.highPassFilter, kHighPassFilters, &tuning->highPassFilter,
                    error);
}

bool MicControls::writeRoute(MicRoute route, std::string* error) {
    const auto index = static_cast<size_t>(route);
    if (index >= mNames.routeItems.size()) {
        return fail(error, mNames.route, "no item for " + std::to_string(index));
    }
    return writeText(*mMixer, mNames.route, mNames.routeItems[index], error);
}

bool MicControls::writeAdc(bool on, std::string* error) {
    return writeText(*mMixer, mNames.adc, mNames.adcItems[on ? 1 : 0], error);
}

bool MicControls::writeUnusedAdcOff(std::string* error) {
    return writeText(*mMixer, mNames.unusedAdc, mNames.unusedAdcOff, error);
}

bool MicControls::writeUplinkRoute(std::string* error) {
    for (const char* control : mNames.uplinkRouteCtls) {
        if (!mMixer->setValues(control, {1})) return fail(error, control, "cannot turn on");
    }
    return true;
}

bool MicControls::writeBias(MicBiasVoltage voltage, std::string* error) {
    return writeItem(*mMixer, mNames.bias, kBiases, voltage, error);
}

bool MicControls::readBias(MicBiasVoltage* voltage, std::string* error) {
    return readItem(*mMixer, mNames.bias, kBiases, voltage, error);
}

}  // namespace aidl::android::hardware::audio::core::p30
