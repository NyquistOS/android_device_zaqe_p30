/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_P30_StoreFile"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/unique_fd.h>

#include "StoreFile.h"

namespace aidl::android::hardware::audio::core::p30 {

bool StoreFile::load(const Parse& parse) const {
    ::android::base::unique_fd fd(TEMP_FAILURE_RETRY(open(mPath.c_str(), O_RDONLY | O_CLOEXEC)));
    if (fd.get() < 0) {
        if (errno != ENOENT) PLOG(ERROR) << __func__ << ": cannot open " << mPath;
        return false;
    }
    struct stat st;
    std::string text;
    std::string error;
    if (fstat(fd.get(), &st) != 0 || st.st_size < 0 ||
        static_cast<size_t>(st.st_size) > mMaxSize) {
        error = "unreadable or too large";
    } else if (!::android::base::ReadFdToString(fd.get(), &text)) {
        error = std::string("cannot read: ") + strerror(errno);
    } else if (parse(text, &error)) {
        return true;
    }
    LOG(ERROR) << __func__ << ": " << mPath << ": " << error << "; starting from the defaults";
    const std::string bad = mPath + ".bad";
    if (rename(mPath.c_str(), bad.c_str()) != 0) {
        PLOG(ERROR) << __func__ << ": cannot keep " << mPath << " as " << bad;
    }
    return false;
}

bool StoreFile::save(const std::string& text) const {
    const std::string tmp = mPath + ".tmp";
    ::android::base::unique_fd fd(TEMP_FAILURE_RETRY(
            open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0660)));
    if (fd.get() < 0) {
        PLOG(ERROR) << __func__ << ": cannot create " << tmp;
        return false;
    }
    if (!::android::base::WriteStringToFd(text, fd.get()) || fsync(fd.get()) != 0) {
        PLOG(ERROR) << __func__ << ": cannot write " << tmp;
        unlink(tmp.c_str());
        return false;
    }
    fd.reset();
    if (rename(tmp.c_str(), mPath.c_str()) != 0) {
        PLOG(ERROR) << __func__ << ": cannot replace " << mPath;
        unlink(tmp.c_str());
        return false;
    }
    // Make the rename itself durable.
    const std::string dir = ::android::base::Dirname(mPath);
    ::android::base::unique_fd dirFd(
            TEMP_FAILURE_RETRY(open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)));
    if (dirFd.get() < 0 || fsync(dirFd.get()) != 0) {
        PLOG(WARNING) << __func__ << ": cannot sync " << dir;
    }
    return true;
}

}  // namespace aidl::android::hardware::audio::core::p30
