/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_Module"

#include <android-base/logging.h>

#include "ModuleP30.h"
#include "StreamInP30.h"
#include "StreamOutP30.h"

using aidl::android::hardware::audio::common::SinkMetadata;
using aidl::android::hardware::audio::common::SourceMetadata;
using aidl::android::media::audio::common::AudioDevice;
using aidl::android::media::audio::common::AudioDeviceDescription;
using aidl::android::media::audio::common::AudioDeviceType;
using aidl::android::media::audio::common::AudioIoFlags;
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

// Nominal latency of the capture front end: 20 ms, in periods of half of
// it. The buffer rounds up to a multiple of 16 frames below 44.1 kHz (160
// frames at 8 kHz, 640 at 32 kHz) and to a power of two at 48 kHz (1024
// frames): every one is a multiple of 16 bytes in 16-bit mono, and far
// below the 48 KiB of the VUL memif.
constexpr int32_t kInputNominalLatencyMs = 20;

bool isHeadsetMic(const AudioPort& port) {
    if (port.ext.getTag() != AudioPortExt::device) return false;
    const AudioDeviceDescription& type = port.ext.get<AudioPortExt::device>().device.type;
    return type.type == AudioDeviceType::IN_HEADSET &&
           type.connection == AudioDeviceDescription::CONNECTION_ANALOG;
}

}  // namespace

ModuleP30::ModuleP30(std::unique_ptr<Configuration>&& config, std::shared_ptr<DacPath> dacPath,
                     std::shared_ptr<CapturePath> capturePath)
    : Module(Type::DEFAULT, std::move(config)),
      mDacPath(std::move(dacPath)),
      mCapturePath(std::move(capturePath)) {}

ndk::ScopedAStatus ModuleP30::createInputStream(StreamContext&& context,
                                                const SinkMetadata& sinkMetadata,
                                                const std::vector<MicrophoneInfo>& microphones,
                                                std::shared_ptr<StreamIn>* result) {
    if (context.isMmap()) {
        LOG(ERROR) << __func__ << ": only PCM streams read by the framework are supported";
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return createStreamInstance<StreamInP30>(result, std::move(context), sinkMetadata,
                                             microphones, mCapturePath);
}

ndk::ScopedAStatus ModuleP30::setMicMute(bool in_mute) {
    // The streams read silence from now on, whatever they record.
    mCapturePath->setMicMute(in_mute);
    return Module::setMicMute(in_mute);
}

void ModuleP30::onExternalDeviceConnectionChanged(const AudioPort& audioPort, bool connected) {
    if (isHeadsetMic(audioPort)) mCapturePath->setHeadsetConnected(connected);
    Module::onExternalDeviceConnectionChanged(audioPort, connected);
}

void ModuleP30::onPrepareToDisconnectExternalDevice(const AudioPort& audioPort) {
    // The headset is gone already: a recording from it moves to the
    // built-in microphone now, before the framework reroutes it.
    if (isHeadsetMic(audioPort)) mCapturePath->setHeadsetConnected(false);
    Module::onPrepareToDisconnectExternalDevice(audioPort);
}

std::vector<MicrophoneInfo> ModuleP30::getMicrophoneInfos() {
    // What is known of the two microphones. The board's microphones are
    // not characterised: sensitivity, directionality, frequency response,
    // position and orientation are left unknown rather than made up.
    std::vector<MicrophoneInfo> result;
    bool builtIn = false, headset = false;
    for (const AudioPort& port : getConfig().ports) {
        if (port.ext.getTag() != AudioPortExt::device) continue;
        const AudioDevice& device = port.ext.get<AudioPortExt::device>().device;
        if (!builtIn && device.type.type == AudioDeviceType::IN_MICROPHONE &&
            device.type.connection.empty()) {
            // The one microphone in the body, alone in its group.
            builtIn = true;
            result.push_back({.id = "builtin_mic",
                              .device = device,
                              .location = MicrophoneInfo::Location::MAINBODY,
                              .group = 0,
                              .indexInTheGroup = 0});
        } else if (!headset && isHeadsetMic(port)) {
            // Whatever headset is plugged in (the device port's template
            // comes first, before any connected copy of it).
            headset = true;
            result.push_back({.id = "headset_mic",
                              .device = device,
                              .location = MicrophoneInfo::Location::PERIPHERAL});
        }
    }
    return result;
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

int32_t ModuleP30::getNominalLatencyMs(const AudioPortConfig& portConfig) {
    const bool input = portConfig.flags.has_value() &&
                       portConfig.flags->getTag() == AudioIoFlags::input;
    return input ? kInputNominalLatencyMs : kNominalLatencyMs;
}

}  // namespace aidl::android::hardware::audio::core::p30
