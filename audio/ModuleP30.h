/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <memory>
#include <vector>

#include "DacPath.h"
#include "core-impl/Module.h"

namespace aidl::android::hardware::audio::core::p30 {

// The "primary" module: the ES9018K2M pair behind the 3.5 mm jack. Its
// output streams (the mixed "primary output" and the bit-perfect "hifi
// output") share the DAC; while the jack is empty they are routed to the
// attached stub device and play into nothing.
class ModuleP30 final : public Module {
  public:
    // 'dacPath' is shared with the DAC settings service (DacService).
    ModuleP30(std::unique_ptr<Configuration>&& config, std::shared_ptr<DacPath> dacPath);

  protected:
    ndk::ScopedAStatus createInputStream(
            StreamContext&& context,
            const ::aidl::android::hardware::audio::common::SinkMetadata& sinkMetadata,
            const std::vector<::aidl::android::media::audio::common::MicrophoneInfo>& microphones,
            std::shared_ptr<StreamIn>* result) override;
    ndk::ScopedAStatus createOutputStream(
            StreamContext&& context,
            const ::aidl::android::hardware::audio::common::SourceMetadata& sourceMetadata,
            const std::optional<::aidl::android::media::audio::common::AudioOffloadInfo>&
                    offloadInfo,
            std::shared_ptr<StreamOut>* result) override;
    ndk::ScopedAStatus populateConnectedDevicePort(
            ::aidl::android::media::audio::common::AudioPort* audioPort,
            int32_t nextPortId) override;
    int32_t getNominalLatencyMs(
            const ::aidl::android::media::audio::common::AudioPortConfig& portConfig) override;

  private:
    const std::shared_ptr<DacPath> mDacPath;
};

}  // namespace aidl::android::hardware::audio::core::p30
