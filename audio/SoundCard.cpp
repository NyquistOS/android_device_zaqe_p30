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

// The MediaTek kernel: the DACs on I2S1, fed by the deep-buffer front end,
// whose pins the machine driver muxes on demand.
const SoundCardLayout kMtkLayout = {
        .dacStream = "Deep_Buffer_PLayback",
        .dacFallbackDevice = 8,
        // The VUL memif, fed by the MT6357's uplink (dai_link "MultiMedia2",
        // the second of the card).
        .captureStream = "MultiMedia1_Capture",
        .captureFallbackDevice = 1,
        .mic = &mic_controls::kMtk,
        .i2sPinsCtl = "Audio_I2S1_Setting",
        .dacRouteCtls = {},
        // The deep-buffer and the I2S0/DL1 front ends, both on I2S1
        // (mt_soc_i2s1_links of the machine driver), under the card's
        // platform device (audio@11220000).
        .dacPowerDownDelayFiles =
                {
                        "/sys/devices/platform/11220000.audio/DEEP_BUFFER_DL_OUTPUT/pmdown_time",
                        "/sys/devices/platform/11220000.audio/I2S0DL1OUTPUT/pmdown_time",
                },
};

// The Android Common Kernel: the DACs on the I2S1 engine, fed by DL1 through
// the interconnect; its pins stay muxed.
const SoundCardLayout kAckLayout = {
        .dacStream = "MultiMedia1_PLayback",
        .dacFallbackDevice = 0,
        // The VUL memif, fed by the ADDA uplink (dai_link "VUL_FE", the
        // third of the card).
        .captureStream = "MultiMedia1_Capture",
        .captureFallbackDevice = 2,
        .mic = &mic_controls::kAck,
        .i2sPinsCtl = nullptr,
        .dacRouteCtls = {"I2S1_CH1 DL1_CH1", "I2S1_CH2 DL1_CH2"},
        // The DL1 front end and the I2S1 back end, under the card's
        // platform device (the "sound" node).
        .dacPowerDownDelayFiles =
                {
                        "/sys/devices/platform/sound/DL1_FE/pmdown_time",
                        "/sys/devices/platform/sound/I2S1_BE/pmdown_time",
                },
};

struct KnownCard {
    // Either is enough: the card's id in brackets, or its name.
    const char* id;
    const char* name;
    const SoundCardLayout* layout;
};

constexpr KnownCard kKnownCards[] = {
        {"[mtsndcard", "mt-snd-card", &kMtkLayout},
        {"[ZAQEP30", "ZAQE P30", &kAckLayout},
};

SoundCard readSoundCard() {
    std::ifstream cards("/proc/asound/cards");
    std::string line;
    while (std::getline(cards, line)) {
        int card;
        if (std::sscanf(line.c_str(), " %d [", &card) != 1) continue;
        for (const KnownCard& known : kKnownCards) {
            if (line.find(known.id) != std::string::npos ||
                line.find(known.name) != std::string::npos) {
                LOG(INFO) << __func__ << ": card " << card << " is " << known.name;
                return {card, known.layout};
            }
        }
    }
    LOG(WARNING) << __func__ << ": no known card listed, using card 0 as "
                 << kKnownCards[0].name;
    return {0, kKnownCards[0].layout};
}

}  // namespace

const SoundCard& findSoundCard() {
    static const SoundCard kSoundCard = readSoundCard();
    return kSoundCard;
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
