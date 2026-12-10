/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/android/hardware/bluetooth/BnBluetoothHci.h>
#include <aidl/android/hardware/bluetooth/IBluetoothHciCallbacks.h>
#include <android-base/unique_fd.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <vector>

#include "async_fd_watcher.h"
#include "h4_protocol.h"

namespace aidl::android::hardware::bluetooth::p30 {

// IBluetoothHci over the MediaTek CONNSYS Bluetooth character device
// (/dev/stpbt, bt_drv_connac1x). The driver powers the Bluetooth function
// on when the node is opened (the WMT core downloads the Bluetooth ROM
// patch at that point) and off when it is closed; reads and writes carry
// H:4 framed packets. After each power-on the controller is given the
// unit's factory settings (address, radio, TX power offset, sleep), which
// connectivity/nvram publishes as ro.vendor.connsys.nvram.bt.* properties.
class BluetoothHci : public BnBluetoothHci {
  public:
    BluetoothHci();

    ndk::ScopedAStatus initialize(const std::shared_ptr<IBluetoothHciCallbacks>& cb) override;
    ndk::ScopedAStatus close() override;
    ndk::ScopedAStatus sendHciCommand(const std::vector<uint8_t>& packet) override;
    ndk::ScopedAStatus sendAclData(const std::vector<uint8_t>& packet) override;
    ndk::ScopedAStatus sendScoData(const std::vector<uint8_t>& packet) override;
    ndk::ScopedAStatus sendIsoData(const std::vector<uint8_t>& packet) override;

    void OnClientDied();

  private:
    enum class State { kClosed, kOpening, kOpen };
    using PacketType = ::android::hardware::bluetooth::hci::PacketType;

    bool Send(PacketType type, const std::vector<uint8_t>& packet);
    void OnEvent(const std::vector<uint8_t>& event);
    bool ConfigureController();
    bool RunCommand(uint16_t opcode, const std::vector<uint8_t>& params);
    void CloseLocked();

    std::mutex state_mutex_;
    State state_ = State::kClosed;
    ::android::base::unique_fd fd_;
    std::shared_ptr<IBluetoothHciCallbacks> cb_;
    std::unique_ptr<::android::hardware::bluetooth::hci::H4Protocol> h4_;
    ::android::hardware::bluetooth::async::AsyncFdWatcher watcher_;
    ndk::ScopedAIBinder_DeathRecipient death_recipient_;

    std::mutex send_mutex_;

    // Commands issued by the HAL itself during initialisation. Until the
    // stack is told initialisation is complete, no event reaches it.
    std::atomic<bool> configuring_ = false;
    std::mutex cmd_mutex_;
    std::condition_variable cmd_cv_;
    uint16_t cmd_opcode_ = 0;
    bool cmd_done_ = false;
    uint8_t cmd_status_ = 0;
};

}  // namespace aidl::android::hardware::bluetooth::p30
