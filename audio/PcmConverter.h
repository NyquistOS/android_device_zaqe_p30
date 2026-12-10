/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstddef>
#include <cstdint>

namespace aidl::android::hardware::audio::core::p30 {

// Sample formats a stream of the primary module can carry.
enum class SampleFormat {
    kInt16,     // AUDIO_FORMAT_PCM_16_BIT
    kInt32,     // AUDIO_FORMAT_PCM_32_BIT
    kFloat,     // AUDIO_FORMAT_PCM_FLOAT
    kQ8_23,     // AUDIO_FORMAT_PCM_8_24_BIT: 24-bit samples in the low bits of an int32
    kPacked24,  // AUDIO_FORMAT_PCM_24_BIT_PACKED: 3 bytes, little endian
};

// Sample formats the deep-buffer front end plays: S16_LE, and S32_LE whose
// 24 most significant bits the AFE carries to I2S1.
enum class PcmWord {
    kS16,
    kS32,
};

// Conversion of the samples of a stream to S32_LE as the AFE plays them: 24
// significant bits, MSB-aligned. Every value on the 24-bit grid, which holds
// every 16-bit and 24-bit sample, converts exactly.

// [-1.0, 1.0) scaled by 2^23 and rounded to the nearest 24-bit step (ties to
// even), so that only what lies below the 24-bit LSB is rounded. Values at or
// beyond full scale, +1.0 included, saturate. NaN carries no signal: it
// plays as silence.
int32_t s32FromFloat(float sample);
// Q8.23 values beyond the 24-bit range saturate instead of wrapping.
int32_t s32FromQ8_23(int32_t sample);
// Three bytes, least significant first.
int32_t s32FromPacked24(const uint8_t* sample);

// Converts the frames of a stream to what the front end plays: always two
// channels (one per DAC, a mono stream plays on both), S16_LE for 16-bit
// streams and S32_LE for everything else.
class PcmConverter {
  public:
    // Whether a stream in 'format' with 'channelCount' channels can be played.
    static bool isSupported(SampleFormat format, size_t channelCount);

    // 'format' and 'channelCount' must be supported.
    PcmConverter(SampleFormat format, size_t channelCount);

    PcmWord pcmWord() const { return mPcmWord; }
    size_t pcmFrameSize() const { return mPcmFrameSize; }
    size_t streamFrameSize() const { return mStreamFrameSize; }
    // Whether the stream's frames are played as they are (16 and 32-bit
    // stereo), without going through convert().
    bool isPassthrough() const { return mPassthrough; }

    // Converts 'frameCount' frames of the stream at 'src' into 'dst', which
    // holds at least frameCount * pcmFrameSize() bytes. The buffers must not
    // overlap.
    void convert(const void* src, void* dst, size_t frameCount) const;

  private:
    const SampleFormat mFormat;
    const size_t mChannelCount;
    const PcmWord mPcmWord;
    const size_t mPcmFrameSize;
    const size_t mStreamFrameSize;
    const bool mPassthrough;
};

}  // namespace aidl::android::hardware::audio::core::p30
