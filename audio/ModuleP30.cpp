/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_Module"

#include <android-base/logging.h>

#include "ModuleP30.h"
#include "StreamOutP30.h"

using aidl::android::hardware::audio::common::SinkMetadata;
using aidl::android::hardware::audio::common::SourceMetadata;
using aidl::android::media::audio::common::AudioDeviceDescription;
using aidl::android::media::audio::common::AudioOffloadInfo;
using aidl::android::media::audio::common::AudioPort;
using aidl::android::media::audio::common::AudioPortConfig;
using aidl::android::media::audio::common::AudioPortExt;
using aidl::android::media::audio::common::MicrophoneInfo;

namespace aidl::android::hardware::audio::core::p30 {

namespace {

// Nominal latency of the deep-buffer front end. The buffer rounds up to a
// power of two from 44.1 kHz on (2048 frames at 44.1 and 48 kHz, 8192
// frames, 64 KiB in 32-bit stereo, at 176.4 and 192 kHz) and to a multiple
// of 16 frames below (320 frames at 8 kHz, in periods of 80, 10 ms). The
// largest stays inside the 144 KiB the front end accepts; every one is a
// multiple of 16 bytes.
constexpr int32_t kNominalLatencyMs = 40;

}  // namespace

ModuleP30::ModuleP30(std::unique_ptr<Configuration>&& config, std::shared_ptr<DacPath> dacPath)
    : Module(Type::DEFAULT, std::move(config)), mDacPath(std::move(dacPath)) {}

ndk::ScopedAStatus ModuleP30::createInputStream(StreamContext&&, const SinkMetadata&,
                                                const std::vector<MicrophoneInfo>&,
                                                std::shared_ptr<StreamIn>*) {
    // The MT6357 codec is not bound on this board: there is nothing to record.
    LOG(ERROR) << __func__ << ": no capture path";
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus ModuleP30::createOutputStream(StreamContext&& context,
                                                 const SourceMetadata& sourceMetadata,
                                                 const std::optional<AudioOffloadInfo>& offloadInfo,
                                                 std::shared_ptr<StreamOut>* result) {
    if (context.isMmap() || context.isOffload()) {
        LOG(ERROR) << __func__ << ": only PCM streams written by the framework are supported";
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return createStreamInstance<StreamOutP30>(result, std::move(context), sourceMetadata,
                                              offloadInfo, mDacPath);
}

ndk::ScopedAStatus ModuleP30::populateConnectedDevicePort(AudioPort* audioPort,
                                                          int32_t nextPortId) {
    if (audioPort->ext.getTag() == AudioPortExt::device &&
        audioPort->ext.get<AudioPortExt::device>().device.type.connection ==
                AudioDeviceDescription::CONNECTION_ANALOG) {
        // Headphones, headsets and line inputs plugged into the jack all sit
        // behind the same DAC: the profiles of the jack's device ports in
        // the configuration are the DAC's, whatever is plugged in.
        return ndk::ScopedAStatus::ok();
    }
    return Module::populateConnectedDevicePort(audioPort, nextPortId);
}

int32_t ModuleP30::getNominalLatencyMs(const AudioPortConfig&) {
    return kNominalLatencyMs;
}

}  // namespace aidl::android::hardware::audio::core::p30
