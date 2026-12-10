/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <algorithm>
#include <cmath>

#include "DacVolume.h"

namespace aidl::android::hardware::audio::core::p30 {

int dacVolumeStep(float volume) {
    if (!(volume > 0.0f)) return 0;
    if (volume >= 1.0f) return kDacVolumeMaxStep;
    // The policy manager hands out volumes whose dB lie on the 0.5 dB grid
    // (see P30_MEDIA_VOLUME_CURVE), off by its approximation of
    // 10^(dB / 20), well under 0.01 dB; rounding to the nearest step lands
    // on the step the software volume would have applied. The smallest
    // positive float is about -900 dB: no overflow.
    const double db = 20.0 * std::log10(static_cast<double>(volume));
    const auto stepsBelowMax = static_cast<int>(std::lround(-db * kDacVolumeStepsPerDb));
    return std::clamp(kDacVolumeMaxStep - stepsBelowMax, 0, kDacVolumeMaxStep);
}

DacChannelSetting dacChannelSetting(float volume) {
    return {.muted = !(volume > 0.0f), .step = dacVolumeStep(volume)};
}

}  // namespace aidl::android::hardware::audio::core::p30
