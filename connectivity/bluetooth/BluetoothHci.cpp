/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "android.hardware.bluetooth-service.p30"

#include "BluetoothHci.h"

#include <fcntl.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <optional>
#include <string>

#include <android-base/logging.h>
#include <android-base/properties.h>
#include <android-base/stringprintf.h>

namespace aidl::android::hardware::bluetooth::p30 {

using ::android::base::GetProperty;
using ::android::base::StringPrintf;
using ::android::base::WaitForPropertyCreation;
using ::android::base::unique_fd;
using ::android::hardware::bluetooth::hci::H4Protocol;

namespace {

constexpr char kDevice[] = "/dev/stpbt";

// Factory settings, published by connectivity/nvram. The source property is
// set last, once the others are in place.
constexpr char kPropSource[] = "ro.vendor.connsys.nvram.bt.source";
constexpr char kPropAddr[] = "ro.vendor.connsys.nvram.bt.addr";
constexpr char kPropRadio[] = "ro.vendor.connsys.nvram.bt.radio";
constexpr char kPropTxPowerOffset[] = "ro.vendor.connsys.nvram.bt.tx_power_offset";
constexpr char kPropSleep[] = "ro.vendor.connsys.nvram.bt.sleep";
constexpr auto kFactoryDataWait = std::chrono::seconds(30);

// MediaTek vendor commands, sent after every power-on and before the reset
// that hands the controller over to the stack (connac 1 sequence).
constexpr uint16_t kOpSetBdAddr = 0xfc1a;         // 6 bytes, least significant first
constexpr uint16_t kOpSetRadio = 0xfc79;          // 8 bytes
constexpr uint16_t kOpSetTxPowerOffset = 0xfc93;  // 16 bytes
constexpr uint16_t kOpSetSleep = 0xfc7a;          // 7 bytes
constexpr uint16_t kOpReset = 0x0c03;
// Firmware log control. The kernel sends it on its own on the Bluetooth
// channel when firmware logging is switched on; its completion must not
// reach a stack that never sent it.
constexpr uint16_t kOpFwLog = 0xfc5d;

constexpr auto kCmdTimeout = std::chrono::seconds(2);

constexpr uint8_t kEventCommandComplete = 0x0e;
constexpr uint8_t kEventCommandStatus = 0x0f;
constexpr uint8_t kEventHardwareError = 0x10;

// The driver rejects writes while the STP queue is full (EAGAIN) and asks
// callers to back off rather than spin.
constexpr int kWriteRetryUs = 2000;
constexpr int kWriteRetries = 1000;

using BdAddr = std::array<uint8_t, 6>;  // most significant byte first

struct FactoryConfig {
    BdAddr addr;
    std::vector<uint8_t> radio;
    std::vector<uint8_t> tx_power_offset;
    std::vector<uint8_t> sleep;
};

std::optional<BdAddr> ParseBdAddr(const std::string& str) {
    BdAddr addr;
    unsigned int b[6];
    char tail;
    if (sscanf(str.c_str(), "%2x:%2x:%2x:%2x:%2x:%2x%c", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5],
               &tail) != 6) {
        return std::nullopt;
    }
    for (int i = 0; i < 6; i++) addr[i] = b[i];
    return addr;
}

std::optional<std::vector<uint8_t>> ParseHex(const std::string& str, size_t size) {
    if (str.size() != size * 2) return std::nullopt;
    std::vector<uint8_t> bytes(size);
    for (size_t i = 0; i < size; i++) {
        unsigned int b;
        char tail;
        if (sscanf(str.substr(i * 2, 2).c_str(), "%2x%c", &b, &tail) != 1) return std::nullopt;
        bytes[i] = b;
    }
    return bytes;
}

std::optional<FactoryConfig> LoadFactoryConfig() {
    if (!WaitForPropertyCreation(kPropSource, kFactoryDataWait)) {
        LOG(ERROR) << "Factory Bluetooth data not published";
        return std::nullopt;
    }
    auto addr = ParseBdAddr(GetProperty(kPropAddr, ""));
    auto radio = ParseHex(GetProperty(kPropRadio, ""), 8);
    auto tx_power_offset = ParseHex(GetProperty(kPropTxPowerOffset, ""), 16);
    auto sleep = ParseHex(GetProperty(kPropSleep, ""), 7);
    if (!addr || !radio || !tx_power_offset || !sleep) {
        LOG(ERROR) << "Incomplete factory Bluetooth data";
        return std::nullopt;
    }
    return FactoryConfig{*addr, std::move(*radio), std::move(*tx_power_offset), std::move(*sleep)};
}

void OnBinderDied(void* cookie) {
    LOG(WARNING) << "Bluetooth stack died";
    static_cast<BluetoothHci*>(cookie)->OnClientDied();
}

}  // namespace

BluetoothHci::BluetoothHci()
    : death_recipient_(AIBinder_DeathRecipient_new(OnBinderDied)) {}

ndk::ScopedAStatus BluetoothHci::initialize(const std::shared_ptr<IBluetoothHciCallbacks>& cb) {
    if (cb == nullptr) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    std::lock_guard<std::mutex> lock(state_mutex_);
    if (state_ != State::kClosed) {
        LOG(ERROR) << "initialize: already initialised";
        cb->initializationComplete(Status::ALREADY_INITIALIZED);
        return ndk::ScopedAStatus::ok();
    }
    state_ = State::kOpening;

    // Opening the node powers the Bluetooth function on, which includes the
    // ROM patch download, so this can take a moment.
    fd_.reset(TEMP_FAILURE_RETRY(open(kDevice, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC)));
    if (!fd_.ok()) {
        PLOG(ERROR) << "Unable to open " << kDevice;
        state_ = State::kClosed;
        cb->initializationComplete(Status::UNABLE_TO_OPEN_INTERFACE);
        return ndk::ScopedAStatus::ok();
    }

    cb_ = cb;
    h4_ = std::make_unique<H4Protocol>(
            fd_.get(),
            [](const std::vector<uint8_t>&) { LOG(ERROR) << "Unexpected command packet"; },
            [this](const std::vector<uint8_t>& p) { cb_->aclDataReceived(p); },
            [this](const std::vector<uint8_t>& p) { cb_->scoDataReceived(p); },
            [this](const std::vector<uint8_t>& p) { OnEvent(p); },
            [this](const std::vector<uint8_t>& p) { cb_->isoDataReceived(p); },
            [] { LOG(ERROR) << "Bluetooth device closed"; });
    watcher_.WatchFdForNonBlockingReads(fd_.get(), [this](int) { h4_->OnDataReady(); });

    if (!ConfigureController()) {
        CloseLocked();
        cb->initializationComplete(Status::HARDWARE_INITIALIZATION_ERROR);
        return ndk::ScopedAStatus::ok();
    }

    AIBinder_linkToDeath(cb_->asBinder().get(), death_recipient_.get(), this);
    state_ = State::kOpen;
    LOG(INFO) << "Bluetooth HCI initialised";
    cb->initializationComplete(Status::SUCCESS);
    return ndk::ScopedAStatus::ok();
}

bool BluetoothHci::ConfigureController() {
    auto config = LoadFactoryConfig();
    if (!config) return false;

    std::vector<uint8_t> addr(config->addr.rbegin(), config->addr.rend());
    configuring_ = true;
    bool ok = RunCommand(kOpSetBdAddr, addr) && RunCommand(kOpSetRadio, config->radio) &&
              RunCommand(kOpSetTxPowerOffset, config->tx_power_offset) &&
              RunCommand(kOpSetSleep, config->sleep) && RunCommand(kOpReset, {});
    configuring_ = false;
    if (ok) LOG(INFO) << "Controller configured (" << GetProperty(kPropSource, "") << ")";
    return ok;
}

bool BluetoothHci::RunCommand(uint16_t opcode, const std::vector<uint8_t>& params) {
    std::vector<uint8_t> cmd = {static_cast<uint8_t>(opcode & 0xff), static_cast<uint8_t>(opcode >> 8),
                                static_cast<uint8_t>(params.size())};
    cmd.insert(cmd.end(), params.begin(), params.end());

    std::unique_lock<std::mutex> lock(cmd_mutex_);
    cmd_opcode_ = opcode;
    cmd_done_ = false;
    if (!Send(PacketType::COMMAND, cmd)) {
        cmd_opcode_ = 0;
        return false;
    }
    bool answered = cmd_cv_.wait_for(lock, kCmdTimeout, [this] { return cmd_done_; });
    cmd_opcode_ = 0;
    if (!answered) {
        LOG(ERROR) << StringPrintf("No answer to command 0x%04x", opcode);
        return false;
    }
    if (cmd_status_ != 0) {
        LOG(ERROR) << StringPrintf("Command 0x%04x failed: 0x%02x", opcode, cmd_status_);
        return false;
    }
    return true;
}

void BluetoothHci::OnEvent(const std::vector<uint8_t>& event) {
    if (event.empty()) return;
    uint16_t opcode = 0;
    uint8_t status = 0;
    if (event.size() >= 6 && event[0] == kEventCommandComplete) {
        opcode = event[3] | (event[4] << 8);
        status = event[5];
    } else if (event.size() >= 6 && event[0] == kEventCommandStatus) {
        opcode = event[4] | (event[5] << 8);
        status = event[2];
    }

    if (configuring_) {
        std::lock_guard<std::mutex> lock(cmd_mutex_);
        if (cmd_opcode_ != 0 && (opcode == cmd_opcode_ || event[0] == kEventHardwareError)) {
            cmd_status_ = opcode == cmd_opcode_ ? status : 0xff;
            cmd_done_ = true;
            cmd_cv_.notify_all();
        } else {
            LOG(WARNING) << StringPrintf("Dropping event 0x%02x during setup", event[0]);
        }
        return;
    }
    if (opcode == kOpFwLog) return;
    cb_->hciEventReceived(event);
}

bool BluetoothHci::Send(PacketType type, const std::vector<uint8_t>& packet) {
    std::vector<uint8_t> frame;
    frame.reserve(packet.size() + 1);
    frame.push_back(static_cast<uint8_t>(type));
    frame.insert(frame.end(), packet.begin(), packet.end());

    std::lock_guard<std::mutex> lock(send_mutex_);
    size_t off = 0;
    int retries = 0;
    while (off < frame.size()) {
        ssize_t ret = TEMP_FAILURE_RETRY(write(fd_.get(), frame.data() + off, frame.size() - off));
        if (ret < 0 && errno == EAGAIN && retries++ < kWriteRetries) {
            usleep(kWriteRetryUs);
            continue;
        }
        if (ret <= 0) {
            PLOG(ERROR) << "Write to " << kDevice << " failed";
            return false;
        }
        off += ret;
    }
    return true;
}

ndk::ScopedAStatus BluetoothHci::sendHciCommand(const std::vector<uint8_t>& packet) {
    Send(PacketType::COMMAND, packet);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus BluetoothHci::sendAclData(const std::vector<uint8_t>& packet) {
    Send(PacketType::ACL_DATA, packet);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus BluetoothHci::sendScoData(const std::vector<uint8_t>& packet) {
    Send(PacketType::SCO_DATA, packet);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus BluetoothHci::sendIsoData(const std::vector<uint8_t>& packet) {
    Send(PacketType::ISO_DATA, packet);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus BluetoothHci::close() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (state_ == State::kOpen) {
        AIBinder_unlinkToDeath(cb_->asBinder().get(), death_recipient_.get(), this);
    }
    CloseLocked();
    return ndk::ScopedAStatus::ok();
}

void BluetoothHci::OnClientDied() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    CloseLocked();
}

void BluetoothHci::CloseLocked() {
    if (state_ == State::kClosed) return;
    watcher_.StopWatchingFileDescriptors();
    h4_.reset();
    // Closing the node powers the Bluetooth function off.
    fd_.reset();
    cb_.reset();
    state_ = State::kClosed;
    LOG(INFO) << "Bluetooth HCI closed";
}

}  // namespace aidl::android::hardware::bluetooth::p30
