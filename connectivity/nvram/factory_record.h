/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace p30::connsys {

// Where a factory record was read from.
enum class RecordSource {
    // The live copy on the nvdata partition (ext4, mounted read-only).
    kNvdata,
    // The factory backup image on the raw nvram partition ("BinRegion").
    kBinRegion,
};

const char* ToString(RecordSource source);

struct Record {
    RecordSource source;
    // The record contents, without the two-byte storage trailer.
    std::vector<uint8_t> payload;
};

// Loads the factory record stored as APCFG/APRDEB/<name>. The nvdata copy is
// used when it is intact; otherwise the copy in the nvram partition backup
// is used. Only payloads whose size is one of |sizes| are accepted, since a
// record of another size has a layout this code does not know.
std::optional<Record> LoadFactoryRecord(const std::string& name, const std::vector<size_t>& sizes);

// Path of the raw nvram partition; its parent disk identifies the eMMC.
extern const char kBinRegionDevice[];

}  // namespace p30::connsys
