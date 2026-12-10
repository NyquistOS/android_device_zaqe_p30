/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_SoundCard"

#include <cstdio>
#include <fstream>
#include <string>

#include <android-base/logging.h>

#include "SoundCard.h"

namespace aidl::android::hardware::audio::core::p30 {

namespace {

constexpr char kCardName[] = "mt-snd-card";
constexpr char kCardId[] = "[mtsndcard";
constexpr int kDefaultCard = 0;

}  // namespace

int findSoundCard() {
    std::ifstream cards("/proc/asound/cards");
    std::string line;
    while (std::getline(cards, line)) {
        int card;
        if (std::sscanf(line.c_str(), " %d [", &card) != 1) continue;
        if (line.find(kCardId) != std::string::npos ||
            line.find(kCardName) != std::string::npos) {
            return card;
        }
    }
    LOG(WARNING) << __func__ << ": " << kCardName << " not listed, using card " << kDefaultCard;
    return kDefaultCard;
}

int findSoundPcm(int card, const char* streamName, bool capture, int fallback) {
    // Lines read "CC-DD: <id> : <name> : playback 1 : capture 1".
    std::ifstream pcms("/proc/asound/pcm");
    std::string line;
    const char* direction = capture ? "capture" : "playback";
    while (std::getline(pcms, line)) {
        int c, d;
        if (std::sscanf(line.c_str(), "%d-%d:", &c, &d) != 2 || c != card) continue;
        if (line.find(streamName) != std::string::npos &&
            line.find(direction) != std::string::npos) {
            return d;
        }
    }
    LOG(WARNING) << __func__ << ": no " << direction << " PCM \"" << streamName
                 << "\" listed, using device " << fallback;
    return fallback;
}

}  // namespace aidl::android::hardware::audio::core::p30
