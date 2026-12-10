/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

namespace aidl::android::hardware::audio::core::p30 {

// The P30's sound card (mt-snd-card) and its PCMs, found by name in
// /proc/asound so that a reordered dai_link list does not silently break
// them. The fallbacks match the dai_link order of the P30 kernel.

// The card's number; card 0 if it is not listed.
int findSoundCard();

// The device number of the PCM of 'card' whose stream name contains
// 'streamName', in the given direction; 'fallback' if none is listed.
int findSoundPcm(int card, const char* streamName, bool capture, int fallback);

}  // namespace aidl::android::hardware::audio::core::p30
