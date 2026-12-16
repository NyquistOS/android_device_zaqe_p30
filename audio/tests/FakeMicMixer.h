/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "CardMixer.h"
#include "MicControlNames.h"

namespace aidl::android::hardware::audio::core::p30 {

// A model of the uplink's controls of one kernel's mt6357 and AFE drivers
// (mic_controls::kMtk or kAck), with their items, ranges and reset values
// (the gain at step 3, "UL HPF" at 35 Hz, "Mic Bias 0 Voltage" at 1.9 V
// from the dts, the ADC and its route off).
class FakeMicMixer final : public CardMixer {
  public:
    explicit FakeMicMixer(const MicControlNames& names = mic_controls::kMtk);

    bool getValues(const std::string& name, std::vector<long>* values) override;
    bool setValues(const std::string& name, const std::vector<long>& values) override;
    bool getEnum(const std::string& name, std::string* value) override;
    bool setEnum(const std::string& name, const std::string& value) override;

    // Writes to this control fail from now on, or work again.
    void failWrites(const std::string& name, bool fail = true);
    // Puts a control in a state, as another client or the driver would.
    void force(const std::string& name, const std::string& item);
    std::string item(const std::string& name);
    std::vector<long> values(const std::string& name);
    // Writes that changed a value, in order, as "control=value".
    std::vector<std::string> changes();
    void clearChanges();

  private:
    struct IntControl {
        std::vector<long> values;
        long min;
        long max;
    };
    struct EnumControl {
        std::vector<std::string> items;
        std::string value;
    };

    std::mutex mLock;
    std::map<std::string, IntControl> mInts;
    std::map<std::string, EnumControl> mEnums;
    std::set<std::string> mFailWrites;
    std::vector<std::string> mChanges;
};

}  // namespace aidl::android::hardware::audio::core::p30
