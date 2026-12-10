/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "CaptureSource.h"

using ::aidl::android::hardware::audio::common::SinkMetadata;
using ::aidl::android::media::audio::common::AudioSource;

namespace aidl::android::hardware::audio::core::p30 {

namespace {

// AudioPolicyManager's source_priority(); 0 for sources an app cannot
// record from this module.
int priorityOf(AudioSource source) {
    switch (source) {
        case AudioSource::VOICE_COMMUNICATION:
            return 9;
        case AudioSource::CAMCORDER:
            return 8;
        case AudioSource::VOICE_PERFORMANCE:
            return 7;
        case AudioSource::UNPROCESSED:
            return 6;
        case AudioSource::DEFAULT:
        case AudioSource::MIC:
            return 5;
        case AudioSource::ECHO_REFERENCE:
            return 4;
        case AudioSource::FM_TUNER:
            return 3;
        case AudioSource::VOICE_RECOGNITION:
            return 2;
        case AudioSource::HOTWORD:
            return 1;
        default:
            return 0;
    }
}

}  // namespace

AudioSource captureSourceOf(const SinkMetadata& metadata) {
    AudioSource top = AudioSource::MIC;
    int topPriority = 0;
    for (const auto& track : metadata.tracks) {
        if (const int priority = priorityOf(track.source); priority > topPriority) {
            top = track.source == AudioSource::DEFAULT ? AudioSource::MIC : track.source;
            topPriority = priority;
        }
    }
    return top;
}

bool isUnprocessedSource(AudioSource source) {
    return source == AudioSource::UNPROCESSED || source == AudioSource::VOICE_RECOGNITION ||
           source == AudioSource::HOTWORD;
}

}  // namespace aidl::android::hardware::audio::core::p30
