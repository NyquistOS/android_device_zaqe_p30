/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <android-base/thread_annotations.h>

#include "DacMixer.h"

struct mixer;
struct mixer_ctl;

namespace aidl::android::hardware::audio::core::p30 {

// The controls of a sound card through tinyalsa, with a mixer handle of its
// own. Thread-safe.
class TinyAlsaDacMixer final : public DacMixer {
  public:
    explicit TinyAlsaDacMixer(int card);
    ~TinyAlsaDacMixer() override;
    TinyAlsaDacMixer(const TinyAlsaDacMixer&) = delete;
    TinyAlsaDacMixer& operator=(const TinyAlsaDacMixer&) = delete;

    bool getValues(const std::string& name, std::vector<long>* values) override;
    bool setValues(const std::string& name, const std::vector<long>& values) override;
    bool getEnum(const std::string& name, std::string* value) override;
    bool setEnum(const std::string& name, const std::string& value) override;

  private:
    struct mixer_ctl* ctlLocked(const std::string& name) REQUIRES(mLock);

    std::mutex mLock;
    const int mCard;
    struct mixer* mMixer GUARDED_BY(mLock) = nullptr;
    std::map<std::string, struct mixer_ctl*> mCtls GUARDED_BY(mLock);
};

}  // namespace aidl::android::hardware::audio::core::p30
