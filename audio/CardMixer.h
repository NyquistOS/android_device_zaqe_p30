/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <string>
#include <vector>

namespace aidl::android::hardware::audio::core::p30 {

// The mixer controls of the sound card, by name: tinyalsa on the device
// (TinyAlsaCardMixer), models of the drivers in the tests.
class CardMixer {
  public:
    virtual ~CardMixer() = default;

    // All values of an integer or boolean control. False if the control is
    // missing or cannot be read.
    virtual bool getValues(const std::string& name, std::vector<long>* values) = 0;
    // Sets all values of an integer or boolean control; 'values' has one
    // per value of the control. False if the control is missing or the
    // driver refuses the values.
    virtual bool setValues(const std::string& name, const std::vector<long>& values) = 0;
    // The selected item of an enumerated control, as its text.
    virtual bool getEnum(const std::string& name, std::string* value) = 0;
    virtual bool setEnum(const std::string& name, const std::string& value) = 0;
};

}  // namespace aidl::android::hardware::audio::core::p30
