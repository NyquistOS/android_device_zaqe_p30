/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <string>

#include <aidl/vendor/nyquist/hardware/audio/mic/HighPassFilter.h>
#include <aidl/vendor/nyquist/hardware/audio/mic/MicBiasVoltage.h>

#include "CardMixer.h"

namespace aidl::android::hardware::audio::core::p30 {

// The uplink as the controls of its drivers: the MT6357 codec
// (sound/soc/mediatek/codec/mt6357) and the AFE's uplink (common_int).
//
// The P30 has a microphone on AIN0 (built in, MICBIAS0) and one on AIN1
// (the headset's, MICBIAS1 from the jack), both AC coupled; AIN2 has none.
// The left preamplifier and ADC take AIN0 or AIN1 ("Mic Select"), the
// right ones AIN2 only: the HAL records the left ADC alone, in mono (the
// VUL memif's mono mode takes the left channel). The right ADC stays off.

// Which input "Mic Select" gives the left preamplifier. kAutomatic leaves
// it to the codec, which follows the jack's microphone report.
enum class MicRoute { kAutomatic, kBuiltIn, kHeadset };

// The gain and filter of a recording.
struct MicTuning {
    int gainDb = 18;
    ::aidl::vendor::nyquist::hardware::audio::mic::HighPassFilter highPassFilter =
            ::aidl::vendor::nyquist::hardware::audio::mic::HighPassFilter::HZ_35;

    bool operator==(const MicTuning&) const = default;
};

// Each returns false, with the control that failed in 'error'.
//
// The preamplifier gain goes to both preamplifiers, the filter to the
// uplink; both apply at once to a running uplink.
bool writeMicTuning(CardMixer& mixer, const MicTuning& tuning, std::string* error);
// The left preamplifier's gain, and the filter.
bool readMicTuning(CardMixer& mixer, MicTuning* tuning, std::string* error);
// Moves a running left ADC to the input at once.
bool writeMicRoute(CardMixer& mixer, MicRoute route, std::string* error);
// Powers the left ADC, with its preamplifier and the bias of its input,
// up or down.
bool writeMicAdc(CardMixer& mixer, bool on, std::string* error);
// Powers the right ADC down; nothing records from it.
bool writeUnusedAdcOff(CardMixer& mixer, std::string* error);
// MICBIAS0, the built-in microphone's bias; applies at once.
bool writeMicBias(CardMixer& mixer,
                  ::aidl::vendor::nyquist::hardware::audio::mic::MicBiasVoltage voltage,
                  std::string* error);
bool readMicBias(CardMixer& mixer,
                 ::aidl::vendor::nyquist::hardware::audio::mic::MicBiasVoltage* voltage,
                 std::string* error);

// Names of the controls, for the tests' model of the drivers.
namespace mic_controls {
inline constexpr char kGain[] = "PGA Capture Volume";
inline constexpr char kHighPassFilter[] = "UL HPF";
inline constexpr char kRoute[] = "Mic Select";
inline constexpr char kLeftAdc[] = "Audio_ADC_1_Switch";
inline constexpr char kRightAdc[] = "Audio_ADC_2_Switch";
inline constexpr char kBias[] = "Mic Bias 0 Voltage";

// The gain control's steps: 0 to 4, 6 dB each from 0 dB.
inline constexpr int kGainStepDb = 6;
inline constexpr long kGainMaxStep = 4;

// Items of the enumerated controls, in the order of the AIDL enums and of
// MicRoute.
inline constexpr const char* kHighPassFilters[] = {"Off",  "5Hz",  "10Hz", "25Hz",
                                                   "35Hz", "50Hz", "75Hz"};
inline constexpr const char* kBiases[] = {"1.7V", "1.8V", "1.9V", "2.0V",
                                          "2.1V", "2.5V", "2.6V"};
inline constexpr const char* kRoutes[] = {"Automatic", "Onboard", "Headset"};
inline constexpr const char* kSwitch[] = {"Off", "On"};
}  // namespace mic_controls

}  // namespace aidl::android::hardware::audio::core::p30
