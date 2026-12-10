/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_CardMixer"

#include <android-base/logging.h>
#include <tinyalsa/mixer.h>

#include "TinyAlsaCardMixer.h"

namespace aidl::android::hardware::audio::core::p30 {

TinyAlsaCardMixer::TinyAlsaCardMixer(int card) : mCard(card) {}

TinyAlsaCardMixer::~TinyAlsaCardMixer() {
    std::lock_guard guard(mLock);
    if (mMixer != nullptr) mixer_close(mMixer);
}

struct mixer_ctl* TinyAlsaCardMixer::ctlLocked(const std::string& name) {
    if (mMixer == nullptr) {
        // Opened on first use, and again after a failure: the card may come
        // up after the HAL.
        mMixer = mixer_open(mCard);
        if (mMixer == nullptr) {
            LOG(ERROR) << __func__ << ": cannot open the mixer of card " << mCard;
            return nullptr;
        }
    }
    if (auto it = mCtls.find(name); it != mCtls.end()) return it->second;
    struct mixer_ctl* ctl = mixer_get_ctl_by_name(mMixer, name.c_str());
    if (ctl == nullptr) {
        LOG(ERROR) << __func__ << ": card " << mCard << " has no control \"" << name << "\"";
        return nullptr;
    }
    mCtls.emplace(name, ctl);
    return ctl;
}

bool TinyAlsaCardMixer::getValues(const std::string& name, std::vector<long>* values) {
    std::lock_guard guard(mLock);
    struct mixer_ctl* ctl = ctlLocked(name);
    if (ctl == nullptr) return false;
    const enum mixer_ctl_type type = mixer_ctl_get_type(ctl);
    if (type != MIXER_CTL_TYPE_INT && type != MIXER_CTL_TYPE_BOOL) return false;
    values->assign(mixer_ctl_get_num_values(ctl), 0);
    // Integer controls hold longs (snd_ctl_elem_value.value.integer).
    if (int err = mixer_ctl_get_array(ctl, values->data(), values->size()); err != 0) {
        LOG(ERROR) << __func__ << ": \"" << name << "\": " << err;
        return false;
    }
    return true;
}

bool TinyAlsaCardMixer::setValues(const std::string& name, const std::vector<long>& values) {
    std::lock_guard guard(mLock);
    struct mixer_ctl* ctl = ctlLocked(name);
    if (ctl == nullptr) return false;
    const enum mixer_ctl_type type = mixer_ctl_get_type(ctl);
    if ((type != MIXER_CTL_TYPE_INT && type != MIXER_CTL_TYPE_BOOL) ||
        values.size() != mixer_ctl_get_num_values(ctl)) {
        LOG(ERROR) << __func__ << ": \"" << name << "\" does not take " << values.size()
                   << " integers";
        return false;
    }
    if (int err = mixer_ctl_set_array(ctl, values.data(), values.size()); err != 0) {
        LOG(ERROR) << __func__ << ": \"" << name << "\": " << err;
        return false;
    }
    return true;
}

bool TinyAlsaCardMixer::getEnum(const std::string& name, std::string* value) {
    std::lock_guard guard(mLock);
    struct mixer_ctl* ctl = ctlLocked(name);
    if (ctl == nullptr || mixer_ctl_get_type(ctl) != MIXER_CTL_TYPE_ENUM) return false;
    const int item = mixer_ctl_get_value(ctl, 0);
    const char* text = item >= 0 ? mixer_ctl_get_enum_string(ctl, item) : nullptr;
    if (text == nullptr) {
        LOG(ERROR) << __func__ << ": \"" << name << "\": cannot read the item";
        return false;
    }
    *value = text;
    return true;
}

bool TinyAlsaCardMixer::setEnum(const std::string& name, const std::string& value) {
    std::lock_guard guard(mLock);
    struct mixer_ctl* ctl = ctlLocked(name);
    if (ctl == nullptr || mixer_ctl_get_type(ctl) != MIXER_CTL_TYPE_ENUM) return false;
    if (int err = mixer_ctl_set_enum_by_string(ctl, value.c_str()); err != 0) {
        LOG(ERROR) << __func__ << ": \"" << name << "\" = " << value << ": " << err;
        return false;
    }
    return true;
}

}  // namespace aidl::android::hardware::audio::core::p30
