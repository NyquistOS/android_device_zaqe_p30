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
