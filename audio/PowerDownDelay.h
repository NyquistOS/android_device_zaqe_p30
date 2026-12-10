/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace aidl::android::hardware::audio::core::p30 {

// How long DAPM keeps the DACs powered once a stream on their DAI links
// closes: the links' pmdown_time.
class PowerDownDelay {
  public:
    virtual ~PowerDownDelay() = default;
    // The delay in ms, read back from the kernel.
    virtual bool get(int32_t* ms) = 0;
    // Sets the delay of every link; false if any of them refused it.
    virtual bool set(int32_t ms) = 0;
};

// The pmdown_time attributes of the DAI links that play through the DACs:
// the deep-buffer and the I2S0/DL1 front ends, both on I2S1
// (mt_soc_i2s1_links of the machine driver), under the card's platform
// device (audio@11220000). The same paths are labelled in genfs_contexts
// and given to the HAL in ueventd.mt6765.rc.
inline const std::vector<std::string>& i2s1PowerDownDelayFiles() {
    static const std::vector<std::string> kFiles = {
            "/sys/devices/platform/11220000.audio/DEEP_BUFFER_DL_OUTPUT/pmdown_time",
            "/sys/devices/platform/11220000.audio/I2S0DL1OUTPUT/pmdown_time",
    };
    return kFiles;
}

class SysfsPowerDownDelay final : public PowerDownDelay {
  public:
    // 'files' are pmdown_time attributes; get() reads the first.
    explicit SysfsPowerDownDelay(std::vector<std::string> files) : mFiles(std::move(files)) {}

    bool get(int32_t* ms) override;
    bool set(int32_t ms) override;

  private:
    const std::vector<std::string> mFiles;
};

}  // namespace aidl::android::hardware::audio::core::p30
