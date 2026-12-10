/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <initializer_list>

#include <gtest/gtest.h>

#include "CaptureSource.h"

using ::aidl::android::hardware::audio::common::RecordTrackMetadata;
using ::aidl::android::hardware::audio::common::SinkMetadata;
using ::aidl::android::media::audio::common::AudioSource;

namespace aidl::android::hardware::audio::core::p30 {
namespace {

SinkMetadata tracks(std::initializer_list<AudioSource> sources) {
    SinkMetadata metadata;
    for (AudioSource source : sources) {
        RecordTrackMetadata track;
        track.source = source;
        metadata.tracks.push_back(track);
    }
    return metadata;
}

TEST(CaptureSourceTest, WithoutTracksRecordsForMic) {
    EXPECT_EQ(captureSourceOf({}), AudioSource::MIC);
    EXPECT_EQ(captureSourceOf(tracks({AudioSource::DEFAULT})), AudioSource::MIC);
}

TEST(CaptureSourceTest, TakesTheTrackOfTheHighestPriority) {
    EXPECT_EQ(captureSourceOf(tracks({AudioSource::VOICE_RECOGNITION, AudioSource::MIC})),
              AudioSource::MIC);
    EXPECT_EQ(captureSourceOf(tracks({AudioSource::MIC, AudioSource::UNPROCESSED})),
              AudioSource::UNPROCESSED);
    EXPECT_EQ(captureSourceOf(tracks({AudioSource::UNPROCESSED, AudioSource::CAMCORDER})),
              AudioSource::CAMCORDER);
    EXPECT_EQ(captureSourceOf(tracks({AudioSource::HOTWORD, AudioSource::VOICE_RECOGNITION})),
              AudioSource::VOICE_RECOGNITION);
    EXPECT_EQ(captureSourceOf(
                      tracks({AudioSource::CAMCORDER, AudioSource::VOICE_COMMUNICATION})),
              AudioSource::VOICE_COMMUNICATION);
}

TEST(CaptureSourceTest, RecognitionAndUnprocessedSourcesAreUnprocessed) {
    EXPECT_TRUE(isUnprocessedSource(AudioSource::UNPROCESSED));
    EXPECT_TRUE(isUnprocessedSource(AudioSource::VOICE_RECOGNITION));
    EXPECT_TRUE(isUnprocessedSource(AudioSource::HOTWORD));
    EXPECT_FALSE(isUnprocessedSource(AudioSource::MIC));
    EXPECT_FALSE(isUnprocessedSource(AudioSource::CAMCORDER));
    EXPECT_FALSE(isUnprocessedSource(AudioSource::VOICE_COMMUNICATION));
    EXPECT_FALSE(isUnprocessedSource(AudioSource::VOICE_PERFORMANCE));
}

}  // namespace
}  // namespace aidl::android::hardware::audio::core::p30
