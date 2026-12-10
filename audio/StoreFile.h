/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <functional>
#include <string>

namespace aidl::android::hardware::audio::core::p30 {

// A file in which a service of the HAL keeps its state (the DACs' and the
// microphones' settings), replaced atomically on every save: a crash or a
// power loss leaves either the old or the new file.
class StoreFile {
  public:
    // Turns the file's text into the state; false, with the reason in
    // 'error', if it is not a valid state.
    using Parse = std::function<bool(const std::string& text, std::string* error)>;

    // 'maxSize' guards against a runaway file; it is not a limit of the
    // state.
    StoreFile(std::string path, size_t maxSize) : mPath(std::move(path)), mMaxSize(maxSize) {}

    // Reads the file and parses it. Returns false if there is no file, or
    // if it cannot be read or parsed: such a file is kept next to it with
    // the suffix ".bad" for inspection, and the caller starts from its
    // defaults.
    bool load(const Parse& parse) const;
    bool save(const std::string& text) const;

    const std::string& path() const { return mPath; }

  private:
    const std::string mPath;
    const size_t mMaxSize;
};

}  // namespace aidl::android::hardware::audio::core::p30
