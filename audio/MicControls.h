/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <memory>
#include <string>

#include <aidl/vendor/nyquist/hardware/audio/mic/HighPassFilter.h>
#include <aidl/vendor/nyquist/hardware/audio/mic/MicBiasVoltage.h>

#include "CardMixer.h"
#include "MicControlNames.h"

namespace aidl::android::hardware::audio::core::p30 {

// Which input the left preamplifier takes. kAutomatic follows the jack's
// microphone report: the codec does where it can (MicControls::followsJack),
// the HAL otherwise.
enum class MicRoute { kAutomatic, kBuiltIn, kHeadset };

// The gain and filter of a recording.
struct MicTuning {
    int gainDb = 18;
    ::aidl::vendor::nyquist::hardware::audio::mic::HighPassFilter highPassFilter =
            ::aidl::vendor::nyquist::hardware::audio::mic::HighPassFilter::HZ_35;

    bool operator==(const MicTuning&) const = default;
};

// The uplink as the controls of the running kernel's drivers (MicControlNames).
// Each write and read returns false, with the control that failed in 'error'.
class MicControls {
  public:
    MicControls(std::shared_ptr<CardMixer> mixer, const MicControlNames& names);
    MicControls(const MicControls&) = delete;
    MicControls& operator=(const MicControls&) = delete;

    const MicControlNames& names() const { return mNames; }
    // Whether the driver takes kAutomatic and follows the jack itself.
    bool followsJack() const { return mNames.routeItems[0] != nullptr; }

    // The preamplifier gain goes to both preamplifiers, the filter to the
    // uplink; both apply at once to a running uplink.
    bool writeTuning(const MicTuning& tuning, std::string* error);
    // The left preamplifier's gain, and the filter.
    bool readTuning(MicTuning* tuning, std::string* error);
    // Moves a running left ADC to the input at once. kAutomatic only where
    // the driver follows the jack.
    bool writeRoute(MicRoute route, std::string* error);
    // Powers the left ADC, with its preamplifier and the bias of its input,
    // up or down (where DAPM powers it: connects it for the capture stream).
    bool writeAdc(bool on, std::string* error);
    // Keeps the right ADC down; nothing records from it.
    bool writeUnusedAdcOff(std::string* error);
    // Routes the uplink to the capture front end.
    bool writeUplinkRoute(std::string* error);
    // MICBIAS0, the built-in microphone's bias; applies at once.
    bool writeBias(::aidl::vendor::nyquist::hardware::audio::mic::MicBiasVoltage voltage,
                   std::string* error);
    bool readBias(::aidl::vendor::nyquist::hardware::audio::mic::MicBiasVoltage* voltage,
                  std::string* error);

  private:
    const std::shared_ptr<CardMixer> mMixer;
    const MicControlNames& mNames;
};

}  // namespace aidl::android::hardware::audio::core::p30
