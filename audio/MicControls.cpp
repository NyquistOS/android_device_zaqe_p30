/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <iterator>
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

template <typename E, size_t N>
bool writeItem(CardMixer& mixer, const char* control, const char* const (&items)[N], E value,
               std::string* error) {
    const auto index = static_cast<size_t>(value);
    if (index >= N) return fail(error, control, "no item for " + std::to_string(index));
    if (!mixer.setEnum(control, items[index])) {
        return fail(error, control, std::string("cannot set \"") + items[index] + "\"");
    }
    return true;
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

bool writeMicTuning(CardMixer& mixer, const MicTuning& tuning, std::string* error) {
    if (tuning.gainDb < 0 || tuning.gainDb % kGainStepDb != 0 ||
        tuning.gainDb / kGainStepDb > kGainMaxStep) {
        return fail(error, kGain, "no step for " + std::to_string(tuning.gainDb) + " dB");
    }
    const long step = tuning.gainDb / kGainStepDb;
    if (!mixer.setValues(kGain, {step, step})) {
        return fail(error, kGain, "cannot set step " + std::to_string(step));
    }
    return writeItem(mixer, kHighPassFilter, kHighPassFilters, tuning.highPassFilter, error);
}

bool readMicTuning(CardMixer& mixer, MicTuning* tuning, std::string* error) {
    std::vector<long> steps;
    if (!mixer.getValues(kGain, &steps) || steps.empty()) return fail(error, kGain, "cannot read");
    if (steps[0] < 0 || steps[0] > kGainMaxStep) {
        return fail(error, kGain, "step " + std::to_string(steps[0]) + " out of range");
    }
    tuning->gainDb = static_cast<int>(steps[0]) * kGainStepDb;
    return readItem(mixer, kHighPassFilter, kHighPassFilters, &tuning->highPassFilter, error);
}

bool writeMicRoute(CardMixer& mixer, MicRoute route, std::string* error) {
    return writeItem(mixer, kRoute, kRoutes, route, error);
}

bool writeMicAdc(CardMixer& mixer, bool on, std::string* error) {
    return writeItem(mixer, kLeftAdc, kSwitch, on ? 1 : 0, error);
}

bool writeUnusedAdcOff(CardMixer& mixer, std::string* error) {
    return writeItem(mixer, kRightAdc, kSwitch, 0, error);
}

bool writeMicBias(CardMixer& mixer, MicBiasVoltage voltage, std::string* error) {
    return writeItem(mixer, kBias, kBiases, voltage, error);
}

bool readMicBias(CardMixer& mixer, MicBiasVoltage* voltage, std::string* error) {
    return readItem(mixer, kBias, kBiases, voltage, error);
}

}  // namespace aidl::android::hardware::audio::core::p30
