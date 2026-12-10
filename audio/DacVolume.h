/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

namespace aidl::android::hardware::audio::core::p30 {

// The digital attenuator of an ES9018K2M ("Digital Playback Volume"): steps
// of 0.5 dB from 0 (-127.5 dB) to kDacVolumeMaxStep (0 dB).
constexpr int kDacVolumeMaxStep = 255;
constexpr int kDacVolumeStepsPerDb = 2;

// What one DAC does for a hardware volume, a linear amplitude in [0, 1].
struct DacChannelSetting {
    // Silence takes the DAC's mute, not its lowest attenuation.
    bool muted;
    // The attenuator step nearest to the volume in dB, saturating at the
    // attenuator's floor (-127.5 dB). Meaningless when muted.
    int step;

    bool operator==(const DacChannelSetting&) const = default;
};

// The attenuator step nearest to 'volume' (0.0 and anything not positive
// give the floor).
int dacVolumeStep(float volume);

DacChannelSetting dacChannelSetting(float volume);

}  // namespace aidl::android::hardware::audio::core::p30
