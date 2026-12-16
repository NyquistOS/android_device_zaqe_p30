/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <string>
#include <vector>

#include "MicControlNames.h"

namespace aidl::android::hardware::audio::core::p30 {

// The P30's sound card as the HAL uses it. The MediaTek kernel's card
// (mt-snd-card) and the Android Common Kernel's (sound/soc/mediatek/mt6765,
// model "ZAQE P30") name the same paths differently; the card listed in
// /proc/asound tells which kernel runs. PCMs are found by stream name so
// that a reordered dai_link list does not silently break them; the
// fallbacks match the dai_link order of each kernel.
struct SoundCardLayout {
    // The DACs' front end: its stream name, and its device number if no
    // PCM of that name is listed.
    const char* dacStream;
    int dacFallbackDevice;
    // The uplink's front end, likewise.
    const char* captureStream;
    int captureFallbackDevice;
    // The uplink's controls.
    const MicControlNames* mic;
    // The control that muxes the I2S1 pins to the AFE while the DACs play;
    // null where the pins stay muxed.
    const char* i2sPinsCtl;
    // Switches that route the DACs' front end to their I2S engine, turned
    // on once the HAL has the card.
    std::vector<std::string> dacRouteCtls;
    // The pmdown_time attributes of the DAI links the DACs play through:
    // how long DAPM keeps them powered once a stream closes.
    std::vector<std::string> dacPowerDownDelayFiles;
};

struct SoundCard {
    int card;
    const SoundCardLayout* layout;
};

// The card's number and layout, from /proc/asound/cards; the MediaTek
// kernel's card 0 if neither card is listed. Read once: the card does not
// change while the HAL runs.
const SoundCard& findSoundCard();

// The device number of the PCM of 'card' whose stream name contains
// 'streamName', in the given direction; 'fallback' if none is listed.
int findSoundPcm(int card, const char* streamName, bool capture, int fallback);

}  // namespace aidl::android::hardware::audio::core::p30
