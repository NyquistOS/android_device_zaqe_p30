/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

// connsys_nvram: hands the per-unit factory data of the CONNSYS radios to
// their drivers.
//
// Wi-Fi: the factory record (MAC address, country code, band enables and
// the board TX power tables) goes to the driver, which applies it at every
// Wi-Fi power-on, together with the derived address below as a fallback.
// The record is passed unmodified: the driver takes the MAC address from it
// when it holds one, else from the CONNSYS eFuse, which only the driver can
// read (the firmware reports it at power-on), else the fallback. It reports
// its choice in its mac_origin attribute or parameter.
//   - MediaTek kernel (gen4m): the record is written to /dev/wmtWifi as
//     "WR-BUF:NVRAM" + record, the fallback to its mac_fallback parameter.
//   - Android Common Kernel (mt76): record and fallback are written in one
//     go to the factory_data attribute of the WMAC, which registers its
//     wiphy (and so wlan0) once it has them.
//
// Bluetooth: the BD address and the radio, TX power offset and sleep
// settings from the factory record are published as read-only properties.
// With the MediaTek kernel, the Bluetooth HAL sends them to the controller
// after each power-on. With the Android Common Kernel, they are handed to
// the kernel's Bluetooth driver (btmtkconnsys), which sends them itself and
// only registers its HCI device once it has them.
//
// Error path: when there is no factory address (for Wi-Fi: none in the
// record and none in the eFuse; for Bluetooth, which has no eFuse address
// on connac 1: none in the record, or the chip's placeholder), the address
// is derived from the eMMC CID, so it is stable for the unit and differs
// between units. The origin of every value is published next to it.

#define LOG_TAG "connsys_nvram"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/properties.h>
#include <android-base/stringprintf.h>
#include <android-base/strings.h>
#include <android-base/unique_fd.h>
#include <openssl/sha.h>

#include "factory_record.h"

namespace p30::connsys {
namespace {

using ::android::base::Basename;
using ::android::base::ReadFileToString;
using ::android::base::Realpath;
using ::android::base::SetProperty;
using ::android::base::StringPrintf;
using ::android::base::Trim;
using ::android::base::WriteStringToFile;
using ::android::base::unique_fd;

using Address = std::array<uint8_t, 6>;  // most significant octet first

// Published properties (ro.vendor.connsys.nvram.*).
constexpr char kPropWifiSource[] = "ro.vendor.connsys.nvram.wifi.source";
constexpr char kPropWifiMacOrigin[] = "ro.vendor.connsys.nvram.wifi.mac_origin";
constexpr char kPropWifiMacFallback[] = "ro.vendor.connsys.nvram.wifi.mac_fallback";
constexpr char kPropBtSource[] = "ro.vendor.connsys.nvram.bt.source";
constexpr char kPropBtAddr[] = "ro.vendor.connsys.nvram.bt.addr";
constexpr char kPropBtAddrOrigin[] = "ro.vendor.connsys.nvram.bt.addr_origin";
constexpr char kPropBtRadio[] = "ro.vendor.connsys.nvram.bt.radio";
constexpr char kPropBtTxPowerOffset[] = "ro.vendor.connsys.nvram.bt.tx_power_offset";
constexpr char kPropBtSleep[] = "ro.vendor.connsys.nvram.bt.sleep";

// Wi-Fi record: WIFI_CFG_PARAM_STRUCT of the gen4m driver
// (include/CFG_Wifi_File.h), 2048 bytes, MAC address at offset 4.
constexpr char kWifiRecord[] = "WIFI";
constexpr size_t kWifiRecordSize = 2048;
constexpr size_t kWifiMacOffset = 4;
constexpr char kWifiDevice[] = "/dev/wmtWifi";
constexpr char kWifiNvramCommand[] = "WR-BUF:NVRAM";
// gen4m: used only when neither the record nor the eFuse has an address.
constexpr char kWifiMacFallbackParam[] =
        "/sys/module/wlan_drv_gen4m_6765/parameters/mac_fallback";
// mt76 (Android Common Kernel): the record (if any) followed by the
// fallback address, all zero when there is none.
constexpr char kWifiKernelDriver[] = "/sys/bus/platform/drivers/mt6765-wmac";
constexpr char kWifiFactoryData[] = "/sys/devices/platform/soc/18000000.wifi/factory_data";

// Bluetooth record. Two layouts exist, 438 bytes (the P30's) and 5132 bytes
// (later BSPs, which only append fields); both start with:
//   0  address (6)       12 radio (6)        18 sleep (7)
//   27 TX power offset (3)                   36 radio extension (2)
//   38 TX power offset extension 1 (3)       41 TX power offset extension 2 (10)
constexpr char kBtRecord[] = "BT_Addr";
const std::vector<size_t> kBtRecordSizes = {438, 5132};
constexpr size_t kBtAddrOffset = 0;
constexpr size_t kBtRadioOffset = 12;
constexpr size_t kBtSleepOffset = 18;
constexpr size_t kBtTxOffsetOffset = 27;
constexpr size_t kBtRadioExtOffset = 36;
constexpr size_t kBtTxOffsetExt1Offset = 38;
constexpr size_t kBtTxOffsetExt2Offset = 41;
constexpr size_t kBtSettingsEnd = 51;

// The address MediaTek's tools leave in a record that was never programmed.
constexpr Address kBtPlaceholderAddr = {0x00, 0x00, 0x46, 0x00, 0x00, 0x01};

// Chip defaults for MT6765 (connac 1, soc1_0), used only when no record
// exists at all. These are the values the P30 itself stores.
const std::vector<uint8_t> kBtDefaultRadio = {0x07, 0x00, 0x00, 0x00, 0x05, 0x07, 0x00, 0x00};
const std::vector<uint8_t> kBtDefaultTxPowerOffset(16, 0xff);
const std::vector<uint8_t> kBtDefaultSleep = {0x03, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00};

// btmtkconnsys (Android Common Kernel): the factory_config attribute takes
// the settings as its vendor commands do: address (least significant octet
// first), radio (8), TX power offsets (16), sleep (7).
constexpr char kBtKernelDriver[] = "/sys/module/btmtkconnsys";
constexpr char kBtFactoryConfig[] =
        "/sys/devices/platform/soc/18002000.connsys/mtk_connsys.bt.0/factory_config";

constexpr auto kDeviceWait = std::chrono::seconds(10);

std::string FormatAddress(const Address& a) {
    return StringPrintf("%02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3], a[4], a[5]);
}

std::string Hex(const std::vector<uint8_t>& bytes) {
    std::string out;
    for (uint8_t b : bytes) out += StringPrintf("%02x", b);
    return out;
}

bool AllEqual(const uint8_t* p, size_t n, uint8_t v) {
    for (size_t i = 0; i < n; i++) {
        if (p[i] != v) return false;
    }
    return true;
}

// The CID of the eMMC holding the nvram partition: 128 bits, unique per
// device, fixed for the life of the hardware.
std::optional<std::string> ReadEmmcCid() {
    std::string node;
    if (!Realpath(kBinRegionDevice, &node)) {
        PLOG(ERROR) << "Unable to resolve " << kBinRegionDevice;
        return std::nullopt;
    }
    // mmcblk0p<N> -> mmcblk0
    std::string disk = Basename(node);
    size_t end = disk.size();
    while (end > 0 && isdigit(static_cast<unsigned char>(disk[end - 1]))) end--;
    if (end == 0 || disk[end - 1] != 'p') {
        LOG(ERROR) << node << " is not an eMMC partition";
        return std::nullopt;
    }
    disk.resize(end - 1);

    std::string path = "/sys/class/block/" + disk + "/device/cid";
    std::string cid;
    if (!ReadFileToString(path, &cid)) {
        PLOG(ERROR) << "Unable to read " << path;
        return std::nullopt;
    }
    cid = Trim(cid);
    bool hex = cid.size() == 32;
    for (char c : cid) hex &= isxdigit(static_cast<unsigned char>(c)) != 0;
    if (!hex || cid.find_first_not_of('0') == std::string::npos) {
        LOG(ERROR) << "Unusable eMMC CID in " << path;
        return std::nullopt;
    }
    return cid;
}

// A locally administered unicast address from SHA-256(label ":" CID).
std::optional<Address> DeriveAddress(const char* label) {
    static const std::optional<std::string> cid = ReadEmmcCid();
    if (!cid) return std::nullopt;
    std::string input = std::string(label) + ":" + *cid;
    uint8_t digest[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const uint8_t*>(input.data()), input.size(), digest);
    Address a;
    std::copy(digest, digest + a.size(), a.begin());
    a[0] = (a[0] & 0xfc) | 0x02;
    return a;
}

bool WaitForDevice(const char* path) {
    auto deadline = std::chrono::steady_clock::now() + kDeviceWait;
    while (access(path, W_OK) != 0) {
        if (std::chrono::steady_clock::now() > deadline) {
            PLOG(ERROR) << path << " did not appear";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return true;
}

void SetProp(const char* name, const std::string& value) {
    if (!SetProperty(name, value)) LOG(ERROR) << "Unable to set " << name;
}

// The address to use when neither the factory record nor the eFuse holds
// one.
std::optional<Address> WifiMacFallback() {
    auto derived = DeriveAddress("wlan");
    if (!derived) {
        LOG(ERROR) << "Wi-Fi: no hardware identifier to derive a fallback MAC address from";
    }
    return derived;
}

// gen4m: hands the driver the fallback address. Returns it, or nullopt when
// the driver did not take it.
std::optional<Address> SetWifiMacFallback(const std::optional<Address>& derived) {
    if (!derived) return std::nullopt;
    if (!WriteStringToFile(FormatAddress(*derived), kWifiMacFallbackParam)) {
        PLOG(ERROR) << "Wi-Fi: unable to set " << kWifiMacFallbackParam;
        return std::nullopt;
    }
    return derived;
}

// mt76: hands the driver the record and the fallback address.
bool WriteWifiFactoryData(const std::vector<uint8_t>* nvram,
                          const std::optional<Address>& fallback) {
    if (!WaitForDevice(kWifiFactoryData)) return false;
    std::string data;
    if (nvram) data.assign(nvram->begin(), nvram->end());
    Address addr = fallback.value_or(Address{});
    data.append(addr.begin(), addr.end());
    unique_fd fd(TEMP_FAILURE_RETRY(open(kWifiFactoryData, O_WRONLY | O_CLOEXEC)));
    ssize_t written = -1;
    if (fd.ok()) written = TEMP_FAILURE_RETRY(write(fd.get(), data.data(), data.size()));
    if (written != static_cast<ssize_t>(data.size())) {
        PLOG(ERROR) << "Wi-Fi: the driver refused the factory data";
        return false;
    }
    return true;
}

bool WriteWifiRecord(const std::vector<uint8_t>& nvram) {
    if (!WaitForDevice(kWifiDevice)) return false;
    std::string command(kWifiNvramCommand);
    command.append(nvram.begin(), nvram.end());
    unique_fd fd(TEMP_FAILURE_RETRY(open(kWifiDevice, O_WRONLY | O_CLOEXEC)));
    ssize_t written = -1;
    if (fd.ok()) written = TEMP_FAILURE_RETRY(write(fd.get(), command.data(), command.size()));
    if (written != static_cast<ssize_t>(command.size())) {
        PLOG(ERROR) << "Wi-Fi: the driver refused the factory record";
        return false;
    }
    return true;
}

void ProvisionWifi() {
    const bool mt76 = access(kWifiKernelDriver, F_OK) == 0;

    // Set before the record, and whether or not a record exists: it is only
    // used when the record and the eFuse both lack an address, and replaces
    // the address the driver would otherwise generate at every power-on.
    auto fallback = WifiMacFallback();
    if (!mt76) fallback = SetWifiMacFallback(fallback);
    SetProp(kPropWifiMacFallback, fallback ? FormatAddress(*fallback) : "none");

    auto record = LoadFactoryRecord(kWifiRecord, {kWifiRecordSize});
    bool applied = false;
    bool record_mac = false;
    if (record) {
        const uint8_t* mac = &record->payload[kWifiMacOffset];
        // The driver's own test: neither zero nor a group address.
        record_mac = !AllEqual(mac, 6, 0x00) && !(mac[0] & 0x01);
        if (!record_mac) {
            LOG(ERROR) << "Wi-Fi: the factory record has no MAC address; the driver "
                          "uses the eFuse address, else the fallback";
        }
        applied = mt76 ? WriteWifiFactoryData(&record->payload, fallback)
                       : WriteWifiRecord(record->payload);
    } else {
        // Nothing to calibrate with: the driver runs on its built-in
        // defaults. mt76 still needs the fallback address to register.
        LOG(ERROR) << "Wi-Fi: no factory record; the radio runs uncalibrated";
        if (mt76) WriteWifiFactoryData(nullptr, fallback);
    }

    // "nvram": the record's address. "chip": the driver picks the eFuse
    // address, else the fallback (see its mac_origin attribute or
    // parameter).
    const char* origin = applied && record_mac ? "nvram" : "chip";
    LOG(INFO) << "Wi-Fi: factory record "
              << (applied ? std::string("from ") + ToString(record->source) + " applied"
                          : std::string("not applied"))
              << ", MAC address from " << origin;
    SetProp(kPropWifiSource, applied ? ToString(record->source) : "absent");
    SetProp(kPropWifiMacOrigin, origin);
}

// Hands the settings to btmtkconnsys, whose HCI device then registers.
bool WriteBtFactoryConfig(const Address& addr, const std::vector<uint8_t>& radio,
                          const std::vector<uint8_t>& tx_power_offset,
                          const std::vector<uint8_t>& sleep) {
    if (!WaitForDevice(kBtFactoryConfig)) return false;
    std::string config(addr.rbegin(), addr.rend());
    config.append(radio.begin(), radio.end());
    config.append(tx_power_offset.begin(), tx_power_offset.end());
    config.append(sleep.begin(), sleep.end());
    unique_fd fd(TEMP_FAILURE_RETRY(open(kBtFactoryConfig, O_WRONLY | O_CLOEXEC)));
    ssize_t written = -1;
    if (fd.ok()) written = TEMP_FAILURE_RETRY(write(fd.get(), config.data(), config.size()));
    if (written != static_cast<ssize_t>(config.size())) {
        PLOG(ERROR) << "Bluetooth: the driver refused the factory data";
        return false;
    }
    return true;
}

void ProvisionBluetooth() {
    auto record = LoadFactoryRecord(kBtRecord, kBtRecordSizes);

    std::optional<Address> addr;
    const char* origin = "factory";
    std::vector<uint8_t> radio = kBtDefaultRadio;
    std::vector<uint8_t> tx_power_offset = kBtDefaultTxPowerOffset;
    std::vector<uint8_t> sleep = kBtDefaultSleep;

    if (record) {
        const uint8_t* r = record->payload.data();
        Address stored;
        std::copy(r + kBtAddrOffset, r + kBtAddrOffset + stored.size(), stored.begin());
        if (!AllEqual(stored.data(), stored.size(), 0x00) &&
            !AllEqual(stored.data(), stored.size(), 0xff) && stored != kBtPlaceholderAddr) {
            addr = stored;
        }
        // A record created but never filled in is all zero past the address.
        if (!AllEqual(r + stored.size(), kBtSettingsEnd - stored.size(), 0x00)) {
            radio.assign(r + kBtRadioOffset, r + kBtRadioOffset + 6);
            radio.insert(radio.end(), r + kBtRadioExtOffset, r + kBtRadioExtOffset + 2);
            tx_power_offset.assign(r + kBtTxOffsetOffset, r + kBtTxOffsetOffset + 3);
            tx_power_offset.insert(tx_power_offset.end(), r + kBtTxOffsetExt1Offset,
                                   r + kBtTxOffsetExt1Offset + 3);
            tx_power_offset.insert(tx_power_offset.end(), r + kBtTxOffsetExt2Offset,
                                   r + kBtTxOffsetExt2Offset + 10);
            sleep.assign(r + kBtSleepOffset, r + kBtSleepOffset + 7);
        } else {
            LOG(ERROR) << "Bluetooth: the factory record is empty, using the chip defaults";
        }
    } else {
        LOG(ERROR) << "Bluetooth: no factory record, using the chip defaults";
    }

    if (!addr) {
        LOG(ERROR) << "Bluetooth: no factory address, deriving one";
        addr = DeriveAddress("bluetooth");
        origin = "derived";
        // Keep clear of the LAPs reserved for inquiry access codes
        // (0x9e8b00-0x9e8b3f).
        if (addr && (*addr)[3] == 0x9e && (*addr)[4] == 0x8b && (*addr)[5] <= 0x3f) {
            (*addr)[5] |= 0x40;
        }
    }

    if (addr) {
        SetProp(kPropBtAddr, FormatAddress(*addr));
        SetProp(kPropBtAddrOrigin, origin);
        if (access(kBtKernelDriver, F_OK) == 0 &&
            WriteBtFactoryConfig(*addr, radio, tx_power_offset, sleep)) {
            LOG(INFO) << "Bluetooth: factory data handed to the driver";
        }
    } else {
        LOG(ERROR) << "Bluetooth: no address available, Bluetooth stays off";
    }
    SetProp(kPropBtRadio, Hex(radio));
    SetProp(kPropBtTxPowerOffset, Hex(tx_power_offset));
    SetProp(kPropBtSleep, Hex(sleep));
    // Published last: the HAL waits for it before reading the others.
    SetProp(kPropBtSource, record ? ToString(record->source) : "absent");
    LOG(INFO) << "Bluetooth: settings from " << (record ? ToString(record->source) : "defaults")
              << ", address " << (addr ? origin : "missing");
}

}  // namespace
}  // namespace p30::connsys

int main(int, char** argv) {
    android::base::InitLogging(argv, android::base::LogdLogger(android::base::SYSTEM));
    p30::connsys::ProvisionBluetooth();
    p30::connsys::ProvisionWifi();
    return 0;
}
