/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * wmtd - bring-up daemon for the MediaTek CONNSYS (WMT) driver stack.
 *
 * The kernel side (connectivity/common in the kernel modules tree) needs a
 * userspace helper for two things:
 *
 *  1. Initialisation, through /dev/wmtdetect: power up the CONNSYS
 *     subsystem, tell the detect driver which chip is present and have it
 *     initialise the WMT core, which then creates /dev/stpwmt.
 *
 *  2. Firmware lookup, through /dev/stpwmt: after the host interface mode
 *     has been configured, the WMT core posts short text requests whenever
 *     it powers the chip on ("srh_patch", "srh_rom_patch", ...). The helper
 *     reads the request, answers it by passing patch tables in with ioctls
 *     and acknowledges it by writing "ok". The kernel waits a few seconds
 *     for that acknowledgement, so the helper has to keep running.
 *
 * The firmware itself is loaded by the kernel with request_firmware(); the
 * tables only carry bare file names plus the load address and type taken
 * from each patch file's header.
 */

#define LOG_TAG "wmtd"

#include <dirent.h>
#include <fcntl.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/signalfd.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/properties.h>
#include <android-base/stringprintf.h>
#include <android-base/strings.h>
#include <android-base/unique_fd.h>

using android::base::GetProperty;
using android::base::ReadFullyAtOffset;
using android::base::SetProperty;
using android::base::StringPrintf;
using android::base::unique_fd;

namespace {

// /dev/wmtdetect (common_detect/wmt_detect.h)
constexpr char kDetectDevice[] = "/dev/wmtdetect";
constexpr unsigned int kDetectSetChipId = _IOW('w', 1, int);
constexpr unsigned int kDetectGetSocChipId = _IOR('w', 3, int);
constexpr unsigned int kDetectDoModuleInit = _IOR('w', 4, int);
constexpr unsigned int kDetectGetAdieChipId = _IOR('w', 9, int);
constexpr unsigned int kDetectSocHwInit = _IOR('w', 10, int);

// /dev/stpwmt (common_main/linux/wmt_dev.c)
constexpr char kWmtDevice[] = "/dev/stpwmt";
constexpr unsigned int kWmtSetStpMode = _IOW(0xa0, 5, int);
constexpr unsigned int kWmtLpbkPowerCtrl = _IOW(0xa0, 7, int);
constexpr unsigned int kWmtGetChipInfo = _IOR(0xa0, 12, int);
constexpr unsigned int kWmtSetLauncherKill = _IOW(0xa0, 13, int);
constexpr unsigned int kWmtSetPatchNum = _IOW(0xa0, 14, int);
// The pointer-argument ioctls are declared with a char * size.
constexpr unsigned int kWmtSetPatchInfo = _IOW(0xa0, 15, char*);
constexpr unsigned int kWmtSetRomPatchInfo = _IOW(0xa0, 31, char*);

// Host interface: STP over BTIF, FM over the common interface.
constexpr int kStpBtifFull = 0x3;
constexpr int kFmComm = 0x2;
constexpr int kStpMode = (kFmComm << 4) | kStpBtifFull;

// LPBK_POWER_CTRL arguments: 2 = power on, 0 = power off.
constexpr int kLpbkOn = 2;
constexpr int kLpbkOff = 0;

// GET_CHIP_INFO selectors.
constexpr int kChipInfoFwVer = 2;

// Kernel limits (wmt_lib.h / wmt_dev.c).
constexpr size_t kNameMax = 255;  // NAME_MAX
constexpr size_t kPatchNameLen = 256;
constexpr uint32_t kMaxPatchNum = 10;
constexpr uint32_t kRomPatchTypeMax = 5;  // WMTDRV_TYPE_ANT

// WMT_PATCH_INFO
struct WmtPatchInfo {
    uint32_t download_seq;
    uint8_t address[4];
    char name[kPatchNameLen];
};

// struct wmt_rom_patch_info
struct WmtRomPatchInfo {
    uint32_t type;
    uint8_t address[4];
    char name[kPatchNameLen];
};

// Both patch header layouts share the first 0x18 bytes: build time (16),
// platform (4), hardware version (2), software version (2). The MCU patch
// header (28 bytes) continues with a 4-byte address word whose first byte
// packs the patch count (high nibble) and download sequence (low nibble).
// The ROM patch header (48 bytes) continues with the EMI address word, whose
// first byte is not part of the address, and the patch type at 0x1f.
constexpr off_t kHdrSwVerOffset = 0x16;
constexpr off_t kHdrAddressOffset = 0x18;
constexpr size_t kRomHdrSize = 0x20;

constexpr char kReadyProp[] = "vendor.connsys.driver.ready";
constexpr char kAdieProp[] = "vendor.connsys.adie.chipid";

struct Options {
    std::string fw_dir = "/vendor/firmware";
    std::string prefix = "soc1_0";
    bool power_on = true;
};

struct PatchFile {
    std::string name;
    uint8_t sw_ver_lo;
    uint8_t address[4];
    uint8_t type;  // ROM patches only
};

unique_fd OpenWithRetry(const char* path, int timeout_ms) {
    constexpr int kStepMs = 100;
    for (int waited = 0;; waited += kStepMs) {
        unique_fd fd(TEMP_FAILURE_RETRY(open(path, O_RDWR | O_NOCTTY | O_CLOEXEC)));
        if (fd.ok()) return fd;
        if (waited >= timeout_ms) {
            PLOG(ERROR) << "Unable to open " << path;
            return {};
        }
        if (waited % 2000 == 0) PLOG(INFO) << "Waiting for " << path;
        usleep(kStepMs * 1000);
    }
}

// Phase 1: power up CONNSYS and initialise the WMT core.
bool InitConnsys() {
    unique_fd fd = OpenWithRetry(kDetectDevice, 30000);
    if (!fd.ok()) return false;

    int ret = ioctl(fd.get(), kDetectSocHwInit, 0);
    if (ret < 0) {
        PLOG(ERROR) << "CONNSYS hardware init failed";
        return false;
    }

    int chip_id = ioctl(fd.get(), kDetectGetSocChipId, 0);
    if (chip_id <= 0) {
        LOG(ERROR) << "Unable to read the SoC chip id (" << chip_id << ")";
        return false;
    }
    LOG(INFO) << StringPrintf("SoC chip id 0x%04x", chip_id);

    if (ioctl(fd.get(), kDetectSetChipId, chip_id) < 0) {
        PLOG(ERROR) << "Unable to set the chip id";
        return false;
    }

    ret = ioctl(fd.get(), kDetectDoModuleInit, chip_id);
    if (ret < 0) {
        LOG(ERROR) << "WMT core init failed (" << ret << ")";
        return false;
    }

    int adie = ioctl(fd.get(), kDetectGetAdieChipId, 0);
    if (adie > 0) {
        LOG(INFO) << StringPrintf("A-die chip id 0x%04x", adie);
        SetProperty(kAdieProp, StringPrintf("0x%04x", adie));
    }
    return true;
}

std::vector<PatchFile> FindPatches(const Options& opts, const std::string& stem, bool rom) {
    std::vector<PatchFile> patches;
    const std::string prefix = opts.prefix + stem;

    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir(opts.fw_dir.c_str()), closedir);
    if (!dir) {
        PLOG(ERROR) << "Unable to open " << opts.fw_dir;
        return patches;
    }

    while (dirent* de = readdir(dir.get())) {
        std::string name = de->d_name;
        if (!android::base::StartsWith(name, prefix) || !android::base::EndsWith(name, ".bin")) {
            continue;
        }
        if (name.size() >= kPatchNameLen) continue;

        std::string path = opts.fw_dir + "/" + name;
        unique_fd fd(TEMP_FAILURE_RETRY(open(path.c_str(), O_RDONLY | O_CLOEXEC)));
        uint8_t hdr[kRomHdrSize];
        if (!fd.ok() || !ReadFullyAtOffset(fd.get(), hdr, sizeof(hdr), 0)) {
            PLOG(WARNING) << "Unable to read the header of " << path;
            continue;
        }

        PatchFile p;
        p.name = name;
        p.sw_ver_lo = hdr[kHdrSwVerOffset + 1];
        memcpy(p.address, &hdr[kHdrAddressOffset], sizeof(p.address));
        p.type = hdr[kRomHdrSize - 1];

        if (rom && p.type >= kRomPatchTypeMax) {
            LOG(WARNING) << "Skipping " << name << ": unknown patch type " << int(p.type);
            continue;
        }
        patches.push_back(p);
    }
    return patches;
}

// Prefer the files built for the running firmware version; fall back to all
// candidates if none match, so that a single shipped set always loads.
std::vector<PatchFile> FilterByFwVersion(std::vector<PatchFile> patches, int fw_ver) {
    if (fw_ver < 0) return patches;
    std::vector<PatchFile> matching;
    for (const auto& p : patches) {
        if (p.sw_ver_lo == (fw_ver & 0xff)) matching.push_back(p);
    }
    if (matching.empty()) {
        LOG(WARNING) << StringPrintf("No patch matches firmware version 0x%x, using all", fw_ver);
        return patches;
    }
    return matching;
}

bool HandleMcuPatchSearch(int wmt_fd, const Options& opts, int fw_ver) {
    static bool patch_num_set = false;

    auto patches = FilterByFwVersion(FindPatches(opts, "_patch", false), fw_ver);
    if (patches.empty()) {
        LOG(ERROR) << "No MCU patch found in " << opts.fw_dir;
        return false;
    }

    uint32_t num = patches.front().address[0] >> 4;
    if (num == 0 || num > kMaxPatchNum || num != patches.size()) {
        LOG(ERROR) << "Inconsistent MCU patch set: header count " << num << ", "
                   << patches.size() << " file(s)";
        return false;
    }

    // The kernel accepts the patch count only once per boot.
    if (!patch_num_set) {
        if (ioctl(wmt_fd, kWmtSetPatchNum, num) < 0) {
            PLOG(ERROR) << "SET_PATCH_NUM failed";
            return false;
        }
        patch_num_set = true;
    }

    for (const auto& p : patches) {
        WmtPatchInfo info = {};
        info.download_seq = p.address[0] & 0x0f;
        if (info.download_seq == 0 || info.download_seq > num) {
            LOG(ERROR) << "Bad download sequence in " << p.name;
            return false;
        }
        memcpy(info.address, p.address, sizeof(info.address));
        info.address[0] = 0;
        strlcpy(info.name, p.name.c_str(), sizeof(info.name));

        LOG(INFO) << StringPrintf("MCU patch %u/%u: %s addr %02x%02x%02x", info.download_seq,
                                  num, info.name, info.address[3], info.address[2],
                                  info.address[1]);
        if (ioctl(wmt_fd, kWmtSetPatchInfo, &info) < 0) {
            PLOG(ERROR) << "SET_PATCH_INFO failed for " << p.name;
            return false;
        }
    }
    return true;
}

bool HandleRomPatchSearch(int wmt_fd, const Options& opts, int fw_ver) {
    auto patches = FilterByFwVersion(FindPatches(opts, "_ram_", true), fw_ver);
    if (patches.empty()) {
        LOG(ERROR) << "No ROM patch found in " << opts.fw_dir;
        return false;
    }

    bool seen[kRomPatchTypeMax] = {};
    for (const auto& p : patches) {
        if (seen[p.type]) {
            LOG(WARNING) << "Ignoring " << p.name << ": type " << int(p.type) << " already set";
            continue;
        }
        seen[p.type] = true;

        WmtRomPatchInfo info = {};
        info.type = p.type;
        memcpy(info.address, p.address, sizeof(info.address));
        info.address[0] = 0;
        strlcpy(info.name, p.name.c_str(), sizeof(info.name));

        LOG(INFO) << StringPrintf("ROM patch type %u: %s addr %02x%02x%02x", info.type, info.name,
                                  info.address[3], info.address[2], info.address[1]);
        if (ioctl(wmt_fd, kWmtSetRomPatchInfo, &info) < 0) {
            PLOG(ERROR) << "SET_ROM_PATCH_INFO failed for " << p.name;
            return false;
        }
    }
    return true;
}

void Reply(int wmt_fd, bool ok) {
    const char* resp = ok ? "ok" : "fail";
    if (TEMP_FAILURE_RETRY(write(wmt_fd, resp, strlen(resp))) < 0) {
        PLOG(ERROR) << "Unable to answer the WMT core";
    }
}

void HandleRequest(int wmt_fd, const Options& opts) {
    char buf[kNameMax + 1] = {};
    ssize_t len = TEMP_FAILURE_RETRY(read(wmt_fd, buf, kNameMax));
    if (len < 0) {
        PLOG(ERROR) << "Unable to read the WMT request";
        return;
    }
    if (len == 0) return;
    buf[len] = '\0';

    std::string cmd = android::base::Trim(buf);
    int fw_ver = ioctl(wmt_fd, kWmtGetChipInfo, kChipInfoFwVer);
    LOG(INFO) << "Request: " << cmd;

    bool ok;
    if (cmd == "srh_patch") {
        ok = HandleMcuPatchSearch(wmt_fd, opts, fw_ver);
    } else if (cmd == "srh_rom_patch") {
        ok = HandleRomPatchSearch(wmt_fd, opts, fw_ver);
    } else if (cmd == "update_patch_version") {
        ok = true;
    } else {
        // UART-only requests (baud rate, open/close STP) never come on SoCs.
        LOG(WARNING) << "Unsupported request: " << cmd;
        ok = false;
    }
    Reply(wmt_fd, ok);
}

// Power CONNSYS on once at boot so that the patches are loaded and the chip
// is checked early. The kernel blocks in this ioctl while it posts patch
// requests, so it must not run on the thread that serves them.
std::atomic_bool gStopping = false;

void PowerOnAtBoot(int wmt_fd) {
    constexpr int kAttempts = 20;
    for (int i = 1; i <= kAttempts && !gStopping; i++) {
        if (ioctl(wmt_fd, kWmtLpbkPowerCtrl, kLpbkOn) == 0) {
            LOG(INFO) << "CONNSYS powered on";
            return;
        }
        PLOG(WARNING) << "CONNSYS power on failed, attempt " << i << "/" << kAttempts;
        ioctl(wmt_fd, kWmtLpbkPowerCtrl, kLpbkOff);
        sleep(1);
    }
    LOG(ERROR) << "Giving up powering CONNSYS on";
}

void Usage(const char* argv0) {
    fprintf(stderr,
            "Usage: %s [-f firmware_dir] [-p patch_prefix] [-n]\n"
            "  -f  directory searched for patches (default /vendor/firmware)\n"
            "  -p  patch file name prefix (default soc1_0)\n"
            "  -n  do not power CONNSYS on at startup\n",
            argv0);
}

}  // namespace

int main(int argc, char** argv) {
    android::base::InitLogging(argv, android::base::LogdLogger(android::base::SYSTEM));

    Options opts;
    int c;
    while ((c = getopt(argc, argv, "f:p:nh")) != -1) {
        switch (c) {
            case 'f':
                opts.fw_dir = optarg;
                break;
            case 'p':
                opts.prefix = optarg;
                break;
            case 'n':
                opts.power_on = false;
                break;
            default:
                Usage(argv[0]);
                return c == 'h' ? 0 : 1;
        }
    }

    // A restart after a crash must not initialise the WMT core again.
    bool first_start = GetProperty(kReadyProp, "") != "yes";
    if (first_start && !InitConnsys()) return 1;

    unique_fd wmt = OpenWithRetry(kWmtDevice, 10000);
    if (!wmt.ok()) return 1;

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGHUP);
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    signal(SIGPIPE, SIG_IGN);
    unique_fd sig(signalfd(-1, &mask, SFD_CLOEXEC));
    if (!sig.ok()) {
        PLOG(ERROR) << "signalfd";
        return 1;
    }

    // Undo the marker a previous instance may have left when it was killed.
    ioctl(wmt.get(), kWmtSetLauncherKill, 0);

    if (ioctl(wmt.get(), kWmtSetStpMode, kStpMode) < 0) {
        PLOG(ERROR) << "Unable to set the STP mode";
        return 1;
    }
    SetProperty(kReadyProp, "yes");
    LOG(INFO) << "WMT core ready";

    if (first_start && opts.power_on) {
        std::thread(PowerOnAtBoot, wmt.get()).detach();
    }

    pollfd fds[] = {
            {.fd = wmt.get(), .events = POLLIN, .revents = 0},
            {.fd = sig.get(), .events = POLLIN, .revents = 0},
    };
    while (true) {
        if (TEMP_FAILURE_RETRY(poll(fds, 2, -1)) < 0) {
            PLOG(ERROR) << "poll";
            break;
        }
        if (fds[1].revents & POLLIN) {
            signalfd_siginfo si;
            if (read(sig.get(), &si, sizeof(si)) == sizeof(si)) {
                LOG(INFO) << "Exiting on signal " << si.ssi_signo;
            }
            break;
        }
        if (fds[0].revents & POLLIN) HandleRequest(wmt.get(), opts);
        if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            LOG(ERROR) << "WMT device error";
            break;
        }
    }

    // Tell the WMT core nobody answers its requests any more.
    gStopping = true;
    ioctl(wmt.get(), kWmtSetLauncherKill, 1);
    return 0;
}
