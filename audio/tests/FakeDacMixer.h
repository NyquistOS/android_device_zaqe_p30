/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "CardMixer.h"

namespace aidl::android::hardware::audio::core::p30 {

// A model of the user controls of the es9018k2m driver, with its ranges,
// its reset values and its rules: "FIR Filter Shape" takes "Custom" only
// once both coefficient stages have been written; status controls are
// read-only.
class FakeDacMixer final : public CardMixer {
  public:
    FakeDacMixer();

    bool getValues(const std::string& name, std::vector<long>* values) override;
    bool setValues(const std::string& name, const std::vector<long>& values) override;
    bool getEnum(const std::string& name, std::string* value) override;
    bool setEnum(const std::string& name, const std::string& value) override;

    // Writes to this control fail from now on, or work again.
    void failWrites(const std::string& name, bool fail = true);
    // Reads of this control fail from now on.
    void failReads(const std::string& name);
    // The status the DACs report.
    void setStatus(bool leftLocked, bool rightLocked, long sampleRate);
    // Writes that changed a value, in order, by control name.
    std::vector<std::string> changes();
    void clearChanges();

  private:
    struct IntControl {
        std::vector<long> values;
        long min;
        long max;
        bool readOnly = false;
    };
    struct EnumControl {
        std::vector<std::string> items;
        std::string value;
    };

    std::mutex mLock;
    std::map<std::string, IntControl> mInts;
    std::map<std::string, EnumControl> mEnums;
    bool mStageLoaded[2] = {false, false};
    std::set<std::string> mFailWrites;
    std::set<std::string> mFailReads;
    std::vector<std::string> mChanges;
};

}  // namespace aidl::android::hardware::audio::core::p30
