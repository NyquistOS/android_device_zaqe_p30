/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/android/hardware/audio/common/SinkMetadata.h>
#include <aidl/android/media/audio/common/AudioSource.h>

namespace aidl::android::hardware::audio::core::p30 {

// The source an input stream records for: that of its track of the highest
// priority, in the audio policy manager's order (VOICE_COMMUNICATION,
// CAMCORDER, VOICE_PERFORMANCE, UNPROCESSED, MIC, ECHO_REFERENCE, FM_TUNER,
// VOICE_RECOGNITION, HOTWORD; DEFAULT counts as MIC). The policy manager
// shares one input stream among its clients and configures it for that
// source; the HAL processes the uplink for it too. MIC without tracks.
::aidl::android::media::audio::common::AudioSource captureSourceOf(
        const ::aidl::android::hardware::audio::common::SinkMetadata& metadata);

// Whether a source records unprocessed: the filter off and a fixed gain.
// UNPROCESSED by definition, VOICE_RECOGNITION and HOTWORD because the
// recognisers expect a flat, level-stable signal (CDD 5.4.1, 5.4.2).
bool isUnprocessedSource(::aidl::android::media::audio::common::AudioSource source);

}  // namespace aidl::android::hardware::audio::core::p30
