/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <array>
#include <span>

namespace aidl::android::hardware::audio::core::p30 {

// The uplink's controls, as one kernel's drivers name them.
//
// The P30 has a microphone on AIN0 (built in, MICBIAS0) and one on AIN1
// (the headset's, MICBIAS1 from the jack), both AC coupled; AIN2 has none.
// The left preamplifier and ADC take AIN0 or AIN1, the right ones AIN2
// only: the HAL records the left ADC alone, in mono (the VUL memif's mono
// mode takes the left channel). The right ADC stays off.
struct MicControlNames {
    // Integer, two values: the gains of the left and right preamplifiers,
    // in steps of mic_controls::kGainStepDb from 0 dB.
    const char* gain;
    // Enumerated, the uplink's filter: items mic_controls::kHighPassFilters.
    const char* highPassFilter;
    // Enumerated, MICBIAS0's voltage: items mic_controls::kBiases, and
    // higher test settings.
    const char* bias;
    // Enumerated, the left preamplifier's input, and its items for each
    // MicRoute, in the order of the enum. kAutomatic's is null where the
    // driver does not follow the jack itself: the HAL picks the input then.
    const char* route;
    std::array<const char*, 3> routeItems;
    // Enumerated, the left ADC's power: its items for off and on. Where
    // DAPM powers the ADC, "on" connects it, and it powers up and down
    // with the capture stream.
    const char* adc;
    std::array<const char*, 2> adcItems;
    // Enumerated, the right ADC, and the item that keeps it off.
    const char* unusedAdc;
    const char* unusedAdcOff;
    // Switches that route the uplink to the capture front end, turned on
    // once the HAL has the card.
    std::span<const char* const> uplinkRouteCtls;
};

namespace mic_controls {

// The MediaTek kernel: the mt6357 codec (sound/soc/mediatek/codec/mt6357),
// which powers the ADC on the switch and follows the jack's microphone
// report on "Automatic", and the AFE's uplink (common_int), routed to the
// VUL memif by the machine driver.
inline constexpr MicControlNames kMtk = {
        .gain = "PGA Capture Volume",
        .highPassFilter = "UL HPF",
        .bias = "Mic Bias 0 Voltage",
        .route = "Mic Select",
        .routeItems = {"Automatic", "Onboard", "Headset"},
        .adc = "Audio_ADC_1_Switch",
        .adcItems = {"Off", "On"},
        .unusedAdc = "Audio_ADC_2_Switch",
        .unusedAdcOff = "Off",
        .uplinkRouteCtls = {},
};

// The Android Common Kernel: the upstream mt6357 codec, whose ADC DAPM
// powers with the capture stream once "Mic Type Mux" connects it (ACC:
// the microphones are AC coupled), and the mt6765 AFE, whose interconnect
// takes the ADDA uplink's left channel to the VUL memif. The jack pins
// keep the headset's input off while no headset is plugged.
inline constexpr const char* kAckUplinkRoutes[] = {"UL1_CH1 ADDA_UL_CH1"};
inline constexpr MicControlNames kAck = {
        .gain = "Mic Volume",
        .highPassFilter = "UL HPF",
        .bias = "Mic Bias 0 Voltage",
        .route = "PGA L Mux",
        .routeItems = {nullptr, "AIN0", "AIN1"},
        .adc = "Mic Type Mux",
        .adcItems = {"Idle", "ACC"},
        .unusedAdc = "PGA R Mux",
        .unusedAdcOff = "None",
        .uplinkRouteCtls = kAckUplinkRoutes,
};

// The gain controls' steps: 0 to 4, 6 dB each from 0 dB.
inline constexpr int kGainStepDb = 6;
inline constexpr long kGainMaxStep = 4;

// Items of the enumerated controls both kernels share, in the order of the
// AIDL enums.
inline constexpr const char* kHighPassFilters[] = {"Off",  "5Hz",  "10Hz", "25Hz",
                                                   "35Hz", "50Hz", "75Hz"};
inline constexpr const char* kBiases[] = {"1.7V", "1.8V", "1.9V", "2.0V",
                                          "2.1V", "2.5V", "2.6V"};

}  // namespace mic_controls

}  // namespace aidl::android::hardware::audio::core::p30
