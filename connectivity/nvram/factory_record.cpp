/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "connsys_nvram"

#include "factory_record.h"

#include <fcntl.h>
#include <unistd.h>

#include <cstring>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/unique_fd.h>

namespace p30::connsys {

const char kBinRegionDevice[] = "/dev/block/by-name/nvram";

namespace {

using ::android::base::ReadFileToString;
using ::android::base::ReadFullyAtOffset;
using ::android::base::unique_fd;

constexpr char kNvdataDir[] = "/mnt/vendor/nvdata/APCFG/APRDEB/";
constexpr char kRecordDir[] = "/APCFG/APRDEB/";

// Storage trailer appended to every record file: a marker byte, then a check
// byte over the payload (added at even offsets, xor-ed in at odd offsets).
constexpr uint8_t kTrailerMarker = 0xaa;
constexpr size_t kTrailerSize = 2;

// The nvram partition is laid out in 128 KiB blocks written in 512-byte
// units. Block 0 starts with three little-endian words (map size, data size,
// clean-boot flag) followed by the map; the data image starts on the block
// after the map.
constexpr size_t kBlockSize = 128 * 1024;
constexpr size_t kWriteUnit = 512;
constexpr size_t kBlockHeaderSize = 12;

// The map: data checksum, common file count, custom file count, a per-image
// title header (28 bytes in older layouts, 40 in current ones), then one
// 140-byte entry per backed-up file: name size, data offset, data size, and
// the file's full path in a 128-byte field.
constexpr size_t kMapFixedSize = 12;
constexpr size_t kTitleHeaderSizes[] = {40, 28};
constexpr size_t kEntrySize = 140;
constexpr size_t kEntryOffsetField = 4;
constexpr size_t kEntrySizeField = 8;
constexpr size_t kEntryPathField = 12;
constexpr size_t kEntryPathSize = 128;

uint32_t Le32(const uint8_t* p) {
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;  // the SoC and the stored format are both little endian
}

uint8_t TrailerCheck(const uint8_t* data, size_t size) {
    uint8_t check = 0;
    for (size_t i = 0; i < size; i++) {
        check = (i & 1) ? (check ^ data[i]) : static_cast<uint8_t>(check + data[i]);
    }
    return check;
}

// Strips and verifies the trailer of a stored record. A file whose size is
// exactly a known payload size was written without a trailer (the trailer is
// only added on its first open by MediaTek's library) and is taken as is.
std::optional<std::vector<uint8_t>> Unwrap(std::vector<uint8_t> stored,
                                           const std::vector<size_t>& sizes,
                                           const std::string& what) {
    for (size_t size : sizes) {
        if (stored.size() == size + kTrailerSize) {
            if (stored[size] != kTrailerMarker ||
                stored[size + 1] != TrailerCheck(stored.data(), size)) {
                LOG(ERROR) << what << ": trailer check failed";
                return std::nullopt;
            }
            stored.resize(size);
            return stored;
        }
        if (stored.size() == size) return stored;
    }
    LOG(ERROR) << what << ": unexpected size " << stored.size();
    return std::nullopt;
}

std::optional<std::vector<uint8_t>> LoadFromNvdata(const std::string& name,
                                                   const std::vector<size_t>& sizes) {
    std::string path = std::string(kNvdataDir) + name;
    std::string contents;
    if (!ReadFileToString(path, &contents)) {
        PLOG(WARNING) << "Unable to read " << path;
        return std::nullopt;
    }
    return Unwrap(std::vector<uint8_t>(contents.begin(), contents.end()), sizes, path);
}

// The data image checksum: 32-bit little-endian words, xor-ed and added in
// turn starting with xor, any tail bytes added as one zero-padded word, the
// result xor-ed with the image size.
uint32_t ImageChecksum(const std::vector<uint8_t>& image) {
    uint32_t sum = 0;
    size_t words = image.size() / 4;
    for (size_t i = 0; i < words; i++) {
        uint32_t w = Le32(&image[i * 4]);
        sum = (i & 1) ? sum + w : sum ^ w;
    }
    uint32_t tail = 0;
    memcpy(&tail, image.data() + words * 4, image.size() % 4);
    sum += tail;
    return sum ^ static_cast<uint32_t>(image.size());
}

class BinRegion {
  public:
    static std::optional<BinRegion> Read();
    std::optional<std::vector<uint8_t>> Find(const std::string& name) const;

  private:
    std::vector<uint8_t> map_;
    std::vector<uint8_t> image_;
    size_t entries_offset_ = 0;
    size_t entries_ = 0;
};

std::optional<BinRegion> BinRegion::Read() {
    unique_fd fd(TEMP_FAILURE_RETRY(open(kBinRegionDevice, O_RDONLY | O_CLOEXEC)));
    if (!fd.ok()) {
        PLOG(ERROR) << "Unable to open " << kBinRegionDevice;
        return std::nullopt;
    }
    off64_t device_size = lseek64(fd.get(), 0, SEEK_END);
    if (device_size < 0) {
        PLOG(ERROR) << "Unable to size " << kBinRegionDevice;
        return std::nullopt;
    }

    uint8_t header[kBlockHeaderSize];
    if (!ReadFullyAtOffset(fd.get(), header, sizeof(header), 0)) {
        PLOG(ERROR) << "Unable to read the nvram partition";
        return std::nullopt;
    }
    uint32_t map_size = Le32(&header[0]);
    uint32_t image_size = Le32(&header[4]);
    if (map_size == 0 || map_size == UINT32_MAX || image_size == 0 || image_size == UINT32_MAX) {
        LOG(WARNING) << "The nvram partition holds no factory backup";
        return std::nullopt;
    }

    // The map takes one block, or two when it does not fit in one.
    size_t map_bytes = (kBlockHeaderSize + map_size + kWriteUnit - 1) / kWriteUnit * kWriteUnit;
    size_t map_blocks = map_bytes > kBlockSize ? 2 : 1;
    if (map_bytes > 2 * kBlockSize || map_size < kMapFixedSize ||
        map_blocks * kBlockSize + image_size > static_cast<uint64_t>(device_size)) {
        LOG(ERROR) << "nvram backup: implausible sizes (map " << map_size << ", data "
                   << image_size << ")";
        return std::nullopt;
    }

    BinRegion region;
    region.map_.resize(map_size);
    region.image_.resize(image_size);
    if (!ReadFullyAtOffset(fd.get(), region.map_.data(), map_size, kBlockHeaderSize) ||
        !ReadFullyAtOffset(fd.get(), region.image_.data(), image_size, map_blocks * kBlockSize)) {
        PLOG(ERROR) << "Unable to read the nvram backup";
        return std::nullopt;
    }

    uint32_t stored = Le32(&region.map_[0]);
    uint32_t computed = ImageChecksum(region.image_);
    if (stored != computed) {
        LOG(ERROR) << std::hex << "nvram backup: checksum mismatch (stored " << stored
                   << ", computed " << computed << ")";
        return std::nullopt;
    }

    for (size_t title : kTitleHeaderSizes) {
        size_t fixed = kMapFixedSize + title;
        if (map_size >= fixed && (map_size - fixed) % kEntrySize == 0) {
            region.entries_offset_ = fixed;
            region.entries_ = (map_size - fixed) / kEntrySize;
            return region;
        }
    }
    LOG(ERROR) << "nvram backup: unknown map layout (size " << map_size << ")";
    return std::nullopt;
}

std::optional<std::vector<uint8_t>> BinRegion::Find(const std::string& name) const {
    std::string suffix = kRecordDir + name;
    for (size_t i = 0; i < entries_; i++) {
        const uint8_t* entry = &map_[entries_offset_ + i * kEntrySize];
        const char* field = reinterpret_cast<const char*>(entry + kEntryPathField);
        std::string path(field, strnlen(field, kEntryPathSize));
        if (path.size() < suffix.size() ||
            path.compare(path.size() - suffix.size(), suffix.size(), suffix) != 0) {
            continue;
        }
        uint32_t offset = Le32(entry + kEntryOffsetField);
        uint32_t size = Le32(entry + kEntrySizeField);
        if (size == 0 || offset > image_.size() || size > image_.size() - offset) {
            LOG(ERROR) << "nvram backup: bad extent for " << path;
            return std::nullopt;
        }
        return std::vector<uint8_t>(image_.begin() + offset, image_.begin() + offset + size);
    }
    LOG(WARNING) << "nvram backup: no entry for " << name;
    return std::nullopt;
}

}  // namespace

const char* ToString(RecordSource source) {
    switch (source) {
        case RecordSource::kNvdata:
            return "nvdata";
        case RecordSource::kBinRegion:
            return "binregion";
    }
    return "unknown";
}

std::optional<Record> LoadFactoryRecord(const std::string& name,
                                        const std::vector<size_t>& sizes) {
    if (auto payload = LoadFromNvdata(name, sizes)) {
        return Record{RecordSource::kNvdata, std::move(*payload)};
    }

    LOG(WARNING) << name << ": nvdata copy unusable, trying the nvram partition backup";
    static const std::optional<BinRegion> region = BinRegion::Read();
    if (!region) return std::nullopt;
    auto stored = region->Find(name);
    if (!stored) return std::nullopt;
    auto payload = Unwrap(std::move(*stored), sizes, std::string("nvram backup ") + name);
    if (!payload) return std::nullopt;
    return Record{RecordSource::kBinRegion, std::move(*payload)};
}

}  // namespace p30::connsys
