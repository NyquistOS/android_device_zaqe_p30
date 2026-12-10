/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <algorithm>
#include <cmath>
#include <cstring>

#include "PcmConverter.h"

namespace aidl::android::hardware::audio::core::p30 {

namespace {

constexpr int32_t kMax24 = (1 << 23) - 1;
constexpr int32_t kMin24 = -(1 << 23);
// 2^23: one 24-bit step is 1 / kFloatScale of full scale.
constexpr float kFloatScale = 8388608.0f;
constexpr size_t kPcmChannelCount = 2;

// A 24-bit sample in the top 24 bits of an S32_LE word.
int32_t msbAligned(int32_t sample24) {
    return static_cast<int32_t>(static_cast<uint32_t>(sample24) << 8);
}

size_t sampleSize(SampleFormat format) {
    switch (format) {
        case SampleFormat::kInt16:
            return sizeof(int16_t);
        case SampleFormat::kPacked24:
            return 3;
        case SampleFormat::kInt32:
        case SampleFormat::kFloat:
        case SampleFormat::kQ8_23:
            return sizeof(int32_t);
    }
    return 0;
}

PcmWord pcmWordFor(SampleFormat format) {
    return format == SampleFormat::kInt16 ? PcmWord::kS16 : PcmWord::kS32;
}

size_t pcmWordSize(PcmWord word) {
    return word == PcmWord::kS16 ? sizeof(int16_t) : sizeof(int32_t);
}

// Writes the converted samples of each frame to both channels of the front
// end (mono), or each to its own (stereo).
template <typename Out, size_t kChannels, typename Convert>
void convertFrames(const uint8_t* src, size_t srcSampleSize, Out* dst, size_t frameCount,
                   Convert convert) {
    static_assert(kChannels == 1 || kChannels == 2);
    for (size_t i = 0; i < frameCount; ++i) {
        const Out first = convert(src);
        src += srcSampleSize;
        if constexpr (kChannels == 1) {
            *dst++ = first;
            *dst++ = first;
        } else {
            const Out second = convert(src);
            src += srcSampleSize;
            *dst++ = first;
            *dst++ = second;
        }
    }
}

template <typename Out, typename Convert>
void convertFrames(const uint8_t* src, size_t srcSampleSize, size_t channelCount, Out* dst,
                   size_t frameCount, Convert convert) {
    if (channelCount == 1) {
        convertFrames<Out, 1>(src, srcSampleSize, dst, frameCount, convert);
    } else {
        convertFrames<Out, 2>(src, srcSampleSize, dst, frameCount, convert);
    }
}

}  // namespace

int32_t s32FromFloat(float sample) {
    if (std::isnan(sample)) return 0;
    if (sample >= 1.0f) return msbAligned(kMax24);
    if (sample <= -1.0f) return msbAligned(kMin24);
    // Scaling by a power of two is exact, and |scaled| < 2^23: only the
    // fraction below the 24-bit LSB is rounded. Just below +1.0 it rounds up
    // to 2^23, which saturates.
    const float scaled = sample * kFloatScale;
    const auto rounded = static_cast<int32_t>(std::nearbyint(scaled));
    return msbAligned(std::min(rounded, kMax24));
}

int32_t s32FromQ8_23(int32_t sample) {
    return msbAligned(std::clamp(sample, kMin24, kMax24));
}

int32_t s32FromPacked24(const uint8_t* sample) {
    return static_cast<int32_t>(static_cast<uint32_t>(sample[0]) << 8 |
                                static_cast<uint32_t>(sample[1]) << 16 |
                                static_cast<uint32_t>(sample[2]) << 24);
}

bool PcmConverter::isSupported(SampleFormat format, size_t channelCount) {
    return sampleSize(format) != 0 && (channelCount == 1 || channelCount == 2);
}

PcmConverter::PcmConverter(SampleFormat format, size_t channelCount)
    : mFormat(format),
      mChannelCount(channelCount),
      mPcmWord(pcmWordFor(format)),
      mPcmFrameSize(pcmWordSize(mPcmWord) * kPcmChannelCount),
      mStreamFrameSize(sampleSize(format) * channelCount),
      mPassthrough(channelCount == kPcmChannelCount &&
                   (format == SampleFormat::kInt16 || format == SampleFormat::kInt32)) {}

void PcmConverter::convert(const void* src, void* dst, size_t frameCount) const {
    if (mPassthrough) {
        std::memcpy(dst, src, frameCount * mPcmFrameSize);
        return;
    }
    const auto* in = static_cast<const uint8_t*>(src);
    const size_t inSampleSize = sampleSize(mFormat);
    // Samples are read with memcpy: the stream's buffer carries no alignment
    // guarantee.
    switch (mFormat) {
        case SampleFormat::kInt16:
            convertFrames(in, inSampleSize, mChannelCount, static_cast<int16_t*>(dst), frameCount,
                          [](const uint8_t* s) {
                              int16_t v;
                              std::memcpy(&v, s, sizeof(v));
                              return v;
                          });
            break;
        case SampleFormat::kInt32:
            convertFrames(in, inSampleSize, mChannelCount, static_cast<int32_t*>(dst), frameCount,
                          [](const uint8_t* s) {
                              int32_t v;
                              std::memcpy(&v, s, sizeof(v));
                              return v;
                          });
            break;
        case SampleFormat::kFloat:
            convertFrames(in, inSampleSize, mChannelCount, static_cast<int32_t*>(dst), frameCount,
                          [](const uint8_t* s) {
                              float v;
                              std::memcpy(&v, s, sizeof(v));
                              return s32FromFloat(v);
                          });
            break;
        case SampleFormat::kQ8_23:
            convertFrames(in, inSampleSize, mChannelCount, static_cast<int32_t*>(dst), frameCount,
                          [](const uint8_t* s) {
                              int32_t v;
                              std::memcpy(&v, s, sizeof(v));
                              return s32FromQ8_23(v);
                          });
            break;
        case SampleFormat::kPacked24:
            convertFrames(in, inSampleSize, mChannelCount, static_cast<int32_t*>(dst), frameCount,
                          s32FromPacked24);
            break;
    }
}

}  // namespace aidl::android::hardware::audio::core::p30
