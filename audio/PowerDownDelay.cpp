/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_PowerDownDelay"

#include <limits>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/parseint.h>
#include <android-base/strings.h>

#include "PowerDownDelay.h"

namespace aidl::android::hardware::audio::core::p30 {

bool SysfsPowerDownDelay::get(int32_t* ms) {
    if (mFiles.empty()) return false;
    std::string text;
    if (!::android::base::ReadFileToString(mFiles.front(), &text)) {
        PLOG(ERROR) << __func__ << ": cannot read " << mFiles.front();
        return false;
    }
    // The attribute is a long; the delays IDac sets fit an int.
    if (!::android::base::ParseInt(::android::base::Trim(text), ms, 0,
                                   std::numeric_limits<int32_t>::max())) {
        LOG(ERROR) << __func__ << ": " << mFiles.front() << " holds \"" << text << "\"";
        return false;
    }
    return true;
}

bool SysfsPowerDownDelay::set(int32_t ms) {
    bool ok = !mFiles.empty();
    for (const std::string& file : mFiles) {
        if (!::android::base::WriteStringToFile(std::to_string(ms), file)) {
            PLOG(ERROR) << __func__ << ": cannot write " << ms << " to " << file;
            ok = false;
        }
    }
    return ok;
}

}  // namespace aidl::android::hardware::audio::core::p30
