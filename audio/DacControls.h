/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <string>

#include <aidl/vendor/nyquist/hardware/audio/dac/DacSettings.h>
#include <aidl/vendor/nyquist/hardware/audio/dac/DacStatus.h>

#include "CardMixer.h"

namespace aidl::android::hardware::audio::core::p30 {

// The user's settings of the ES9018K2M pair as the controls of its driver
// (sound/soc/codecs/es9018k2m.c, "DAC" prefix on this card), every one in
// the driver's own unit: see the driver's header comment for the controls
// and IDac's DacSettings for the settings.
//
// The stream volume and mute ("DAC Left/Right Digital Playback ...") are
// DacPath's and are not touched here.

// Writes all of 'settings'. The custom filter is written before the shape
// selects it, and after the shape leaves it, as the driver only selects
// CUSTOM with both stages loaded; an unset customFilter loads zeros. The
// THD coefficients are written before the compensation is switched on.
// Returns false, with the control that failed in 'error', at the first
// failure.
bool writeDacSettings(CardMixer& mixer,
                      const ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings& settings,
                      std::string* error);

// Reads all of the settings back. Coefficients that are all zero, with the
// default symmetry, are no custom filter: that is what the driver holds
// until one is loaded.
bool readDacSettings(CardMixer& mixer,
                     ::aidl::vendor::nyquist::hardware::audio::dac::DacSettings* settings,
                     std::string* error);

// Lock and measured rate. Controls that cannot be read count as unlocked
// and unknown.
::aidl::vendor::nyquist::hardware::audio::dac::DacStatus readDacStatus(CardMixer& mixer);

// Names of the controls, for the tests' model of the driver.
namespace dac_controls {
inline constexpr char kMasterTrim[] = "DAC Master Trim Volume";
inline constexpr char kBalance[] = "DAC Balance Playback Volume";
inline constexpr char kFilterShape[] = "DAC FIR Filter Shape";
inline constexpr char kStage1[] = "DAC Custom Filter Stage 1 Coefficients";
inline constexpr char kStage2[] = "DAC Custom Filter Stage 2 Coefficients";
inline constexpr char kSymmetry[] = "DAC Custom Filter Stage 2 Symmetry";
inline constexpr char kIirBandwidth[] = "DAC IIR Bandwidth";
inline constexpr char kDeemphasis[] = "DAC De-emphasis";
inline constexpr char kDpllBandwidth[] = "DAC DPLL I2S Bandwidth";
inline constexpr char kDpllLockSpeed[] = "DAC DPLL Lock Speed";
inline constexpr char kMuteOnUnlock[] = "DAC Mute On Unlock Switch";
inline constexpr char kGroundOnUnlock[] = "DAC Ground On Unlock Switch";
inline constexpr char kThdSwitch[] = "DAC THD Compensation Switch";
inline constexpr char kThdC2[] = "DAC THD Compensation C2";
inline constexpr char kThdC3[] = "DAC THD Compensation C3";
inline constexpr char kAutomuteTime[] = "DAC Automute Time";
inline constexpr char kAutomuteLevel[] = "DAC Automute Level";
inline constexpr char kAutomuteRamp[] = "DAC Automute Ramp Switch";
inline constexpr char kVolumeRampRate[] = "DAC Volume Ramp Rate";
inline constexpr char kSoftStartTime[] = "DAC Soft Start Time";
inline constexpr char kPolarityInvert[] = "DAC Polarity Invert Switch";
inline constexpr char kOscillatorBias[] = "DAC Oscillator Bias";
inline constexpr char kLeftLock[] = "DAC Left DPLL Lock";
inline constexpr char kRightLock[] = "DAC Right DPLL Lock";
inline constexpr char kSampleRate[] = "DAC Sample Rate";

// Items of the enumerated controls, in the order of the AIDL enums.
inline constexpr const char* kFilterShapes[] = {"Fast Roll-off", "Slow Roll-off",
                                                "Minimum Phase", "Custom"};
inline constexpr const char* kSymmetries[] = {"Sine (27 Taps)", "Cosine (28 Taps)"};
inline constexpr const char* kIirBandwidths[] = {"1.0757 fs", "1.1338 fs", "1.3605 fs",
                                                 "1.5873 fs", "Bypass"};
inline constexpr const char* kDeemphases[] = {"Off", "32 kHz", "44.1 kHz", "48 kHz"};
inline constexpr const char* kOscillatorBiases[] = {"Full", "3/4", "1/2", "1/4"};
}  // namespace dac_controls

}  // namespace aidl::android::hardware::audio::core::p30
