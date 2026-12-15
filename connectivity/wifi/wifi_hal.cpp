/*
 * SPDX-FileCopyrightText: The NyquistOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

// Wi-Fi vendor HAL library of the P30 on the Android Common Kernel.
//
// The Wi-Fi function of the MT6765 is driven there by mac80211 (mt76,
// mt7615e), which has no vendor commands: everything this library reports
// comes from the standard nl80211 interface and ethtool, and everything it
// does not implement stays on the stubs of the AIDL HAL (not supported).
//
// It provides the interfaces of the wiphy (wlan0, which mac80211 creates,
// p2p0, created here for the P2P management of wpa_supplicant since the
// driver has no P2P device interface type, and the soft AP interfaces the
// framework asks for), the feature set derived from the wiphy's
// capabilities, its valid channels, the regulatory country and the driver
// and firmware versions.
//
// The AIDL HAL loads it through /vendor/etc/wifi/vendor_hals/p30.xml.

#define LOG_TAG "WifiHAL-p30"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/ethtool.h>
#include <linux/nl80211.h>
#include <linux/sockios.h>
#include <net/if.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <list>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <log/log.h>
#include <netlink/genl/ctrl.h>
#include <netlink/genl/genl.h>
#include <netlink/msg.h>
#include <netlink/netlink.h>

#include <hardware_legacy/wifi_hal.h>

namespace {

constexpr char kWlanIface[] = "wlan0";
constexpr char kP2pIface[] = "p2p0";
constexpr auto kDriverReadyTimeout = std::chrono::seconds(10);
constexpr auto kDriverReadyPoll = std::chrono::milliseconds(100);

using Address = std::array<uint8_t, 6>;

// Capabilities of the wiphy, from NL80211_CMD_GET_WIPHY.
struct WiphyInfo {
    struct Channel {
        uint32_t freq;
        bool radar;
    };
    std::vector<Channel> channels_2g;
    std::vector<Channel> channels_5g;
    uint32_t iftypes = 0;      // BIT(enum nl80211_iftype)
    uint32_t features = 0;     // enum nl80211_feature_flags
    bool tdls = false;
    bool offchannel_tx = false;
    bool sched_scan = false;
    bool ap_sta = false;       // AP and STA in one interface combination
};

}  // namespace

struct wifi_interface_info {
    struct wifi_info* hal;
    std::string name;
};

struct wifi_info {
    std::mutex lock;
    nl_sock* sock = nullptr;
    int nl80211 = -1;
    uint32_t wiphy = 0;
    int stop_fd = -1;  // eventfd: the event loop returns when it is signalled
    wifi_cleaned_up_handler cleaned_up = nullptr;
    // Interface handles stay valid until wifi_cleanup(): the AIDL HAL keeps
    // them across re-enumerations.
    std::list<wifi_interface_info> ifaces;
    std::vector<wifi_interface_handle> handles;
    std::vector<std::string> created;  // interfaces this library created
};

namespace {

bool ReadFile(const std::string& path, std::string* out) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char buf[256];
    ssize_t n = TEMP_FAILURE_RETRY(read(fd, buf, sizeof(buf) - 1));
    close(fd);
    if (n < 0) return false;
    buf[n] = '\0';
    *out = buf;
    while (!out->empty() && (out->back() == '\n' || out->back() == ' ')) out->pop_back();
    return true;
}

// The wiphy index of a network interface, if it is a wireless one.
bool IfaceWiphy(const std::string& name, uint32_t* wiphy) {
    std::string index;
    if (!ReadFile("/sys/class/net/" + name + "/phy80211/index", &index)) return false;
    char* end;
    unsigned long v = strtoul(index.c_str(), &end, 10);
    if (index.empty() || *end) return false;
    *wiphy = static_cast<uint32_t>(v);
    return true;
}

bool ReadAddress(const std::string& name, Address* addr) {
    std::string text;
    if (!ReadFile("/sys/class/net/" + name + "/address", &text)) return false;
    unsigned int b[6];
    if (sscanf(text.c_str(), "%x:%x:%x:%x:%x:%x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6)
        return false;
    for (int i = 0; i < 6; i++) (*addr)[i] = static_cast<uint8_t>(b[i]);
    return true;
}

// Sends an nl80211 request and runs |on_msg| on every reply message.
// Returns 0 or a negative errno.
int Nl80211Request(wifi_info* hal, uint8_t cmd, int flags,
                   const std::function<bool(nl_msg*)>& fill,
                   const std::function<void(nlattr**)>& on_msg) {
    nl_msg* msg = nlmsg_alloc();
    if (!msg) return -ENOMEM;
    if (!genlmsg_put(msg, NL_AUTO_PORT, NL_AUTO_SEQ, hal->nl80211, 0, flags, cmd, 0) ||
        (fill && !fill(msg))) {
        nlmsg_free(msg);
        return -ENOBUFS;
    }

    struct State {
        int err = 1;
        const std::function<void(nlattr**)>* on_msg;
    } state;
    state.on_msg = &on_msg;

    nl_cb* cb = nl_cb_alloc(NL_CB_DEFAULT);
    if (!cb) {
        nlmsg_free(msg);
        return -ENOMEM;
    }
    nl_cb_err(
            cb, NL_CB_CUSTOM,
            [](sockaddr_nl*, nlmsgerr* err, void* arg) -> int {
                static_cast<State*>(arg)->err = err->error;
                return NL_STOP;
            },
            &state);
    nl_cb_set(
            cb, NL_CB_FINISH, NL_CB_CUSTOM,
            [](nl_msg*, void* arg) -> int {
                static_cast<State*>(arg)->err = 0;
                return NL_SKIP;
            },
            &state);
    nl_cb_set(
            cb, NL_CB_ACK, NL_CB_CUSTOM,
            [](nl_msg*, void* arg) -> int {
                static_cast<State*>(arg)->err = 0;
                return NL_STOP;
            },
            &state);
    nl_cb_set(
            cb, NL_CB_VALID, NL_CB_CUSTOM,
            [](nl_msg* m, void* arg) -> int {
                auto* s = static_cast<State*>(arg);
                if (*s->on_msg) {
                    nlattr* tb[NL80211_ATTR_MAX + 1];
                    genlmsghdr* gnlh = static_cast<genlmsghdr*>(nlmsg_data(nlmsg_hdr(m)));
                    nla_parse(tb, NL80211_ATTR_MAX, genlmsg_attrdata(gnlh, 0),
                              genlmsg_attrlen(gnlh, 0), nullptr);
                    (*s->on_msg)(tb);
                }
                return NL_SKIP;
            },
            &state);

    int ret = nl_send_auto(hal->sock, msg);
    nlmsg_free(msg);
    while (ret >= 0 && state.err > 0) ret = nl_recvmsgs(hal->sock, cb);
    nl_cb_put(cb);

    if (ret < 0) return -EIO;
    return state.err;
}

void ParseBand(nlattr* band, std::vector<WiphyInfo::Channel>* out) {
    nlattr* tb_band[NL80211_BAND_ATTR_MAX + 1];
    nla_parse(tb_band, NL80211_BAND_ATTR_MAX, static_cast<nlattr*>(nla_data(band)), nla_len(band),
              nullptr);
    if (!tb_band[NL80211_BAND_ATTR_FREQS]) return;

    nlattr* freq;
    int rem;
    nla_for_each_nested(freq, tb_band[NL80211_BAND_ATTR_FREQS], rem) {
        nlattr* tb[NL80211_FREQUENCY_ATTR_MAX + 1];
        nla_parse(tb, NL80211_FREQUENCY_ATTR_MAX, static_cast<nlattr*>(nla_data(freq)),
                  nla_len(freq), nullptr);
        if (!tb[NL80211_FREQUENCY_ATTR_FREQ] || tb[NL80211_FREQUENCY_ATTR_DISABLED]) continue;
        out->push_back({nla_get_u32(tb[NL80211_FREQUENCY_ATTR_FREQ]),
                        tb[NL80211_FREQUENCY_ATTR_RADAR] != nullptr});
    }
}

// Whether one interface combination allows an AP and a station at once.
bool CombinationHasApSta(nlattr* comb) {
    nlattr* tb[NUM_NL80211_IFACE_COMB];
    nla_parse(tb, MAX_NL80211_IFACE_COMB, static_cast<nlattr*>(nla_data(comb)), nla_len(comb),
              nullptr);
    if (!tb[NL80211_IFACE_COMB_LIMITS] || !tb[NL80211_IFACE_COMB_MAXNUM] ||
        nla_get_u32(tb[NL80211_IFACE_COMB_MAXNUM]) < 2)
        return false;

    // Each limit bounds the number of interfaces of its types; AP + STA fits
    // if both types are allowed and the limits leave room for two.
    bool ap = false, sta = false;
    uint32_t shared_max = 0;
    nlattr* limit;
    int rem;
    nla_for_each_nested(limit, tb[NL80211_IFACE_COMB_LIMITS], rem) {
        nlattr* tl[NUM_NL80211_IFACE_LIMIT];
        nla_parse(tl, MAX_NL80211_IFACE_LIMIT, static_cast<nlattr*>(nla_data(limit)),
                  nla_len(limit), nullptr);
        if (!tl[NL80211_IFACE_LIMIT_TYPES] || !tl[NL80211_IFACE_LIMIT_MAX]) continue;
        uint32_t max = nla_get_u32(tl[NL80211_IFACE_LIMIT_MAX]);
        bool has_ap = nla_find(static_cast<nlattr*>(nla_data(tl[NL80211_IFACE_LIMIT_TYPES])),
                               nla_len(tl[NL80211_IFACE_LIMIT_TYPES]), NL80211_IFTYPE_AP);
        bool has_sta = nla_find(static_cast<nlattr*>(nla_data(tl[NL80211_IFACE_LIMIT_TYPES])),
                                nla_len(tl[NL80211_IFACE_LIMIT_TYPES]), NL80211_IFTYPE_STATION);
        ap |= has_ap;
        sta |= has_sta;
        if (has_ap && has_sta) shared_max = std::max(shared_max, max);
    }
    // Separate limits each allow one; a shared one must allow two.
    return ap && sta && (shared_max == 0 || shared_max >= 2);
}

int GetWiphyInfo(wifi_info* hal, WiphyInfo* info) {
    *info = WiphyInfo();
    return Nl80211Request(
            hal, NL80211_CMD_GET_WIPHY, NLM_F_DUMP,
            [hal](nl_msg* msg) {
                return nla_put_u32(msg, NL80211_ATTR_WIPHY, hal->wiphy) == 0 &&
                       nla_put_flag(msg, NL80211_ATTR_SPLIT_WIPHY_DUMP) == 0;
            },
            [hal, info](nlattr** tb) {
                // A split dump of one wiphy, but the kernel may still
                // include others.
                if (!tb[NL80211_ATTR_WIPHY] || nla_get_u32(tb[NL80211_ATTR_WIPHY]) != hal->wiphy)
                    return;
                if (tb[NL80211_ATTR_WIPHY_BANDS]) {
                    nlattr* band;
                    int rem;
                    nla_for_each_nested(band, tb[NL80211_ATTR_WIPHY_BANDS], rem) {
                        switch (nla_type(band)) {
                            case NL80211_BAND_2GHZ:
                                ParseBand(band, &info->channels_2g);
                                break;
                            case NL80211_BAND_5GHZ:
                                ParseBand(band, &info->channels_5g);
                                break;
                            default:
                                break;
                        }
                    }
                }
                if (tb[NL80211_ATTR_SUPPORTED_IFTYPES]) {
                    nlattr* type;
                    int rem;
                    nla_for_each_nested(type, tb[NL80211_ATTR_SUPPORTED_IFTYPES], rem) {
                        if (nla_type(type) < 32) info->iftypes |= 1u << nla_type(type);
                    }
                }
                if (tb[NL80211_ATTR_INTERFACE_COMBINATIONS]) {
                    nlattr* comb;
                    int rem;
                    nla_for_each_nested(comb, tb[NL80211_ATTR_INTERFACE_COMBINATIONS], rem) {
                        info->ap_sta |= CombinationHasApSta(comb);
                    }
                }
                if (tb[NL80211_ATTR_FEATURE_FLAGS])
                    info->features |= nla_get_u32(tb[NL80211_ATTR_FEATURE_FLAGS]);
                if (tb[NL80211_ATTR_TDLS_SUPPORT]) info->tdls = true;
                if (tb[NL80211_ATTR_OFFCHANNEL_TX_OK]) info->offchannel_tx = true;
                if (tb[NL80211_ATTR_MAX_NUM_SCHED_SCAN_SSIDS] &&
                    nla_get_u8(tb[NL80211_ATTR_MAX_NUM_SCHED_SCAN_SSIDS]) > 0)
                    info->sched_scan = true;
            });
}

// Refreshes the interface list: every network interface of the wiphy.
void UpdateIfaces(wifi_info* hal) {
    DIR* dir = opendir("/sys/class/net");
    std::vector<std::string> names;
    if (dir) {
        while (dirent* e = readdir(dir)) {
            uint32_t wiphy;
            if (e->d_name[0] == '.') continue;
            if (IfaceWiphy(e->d_name, &wiphy) && wiphy == hal->wiphy) names.push_back(e->d_name);
        }
        closedir(dir);
    }

    for (const auto& name : names) {
        bool known = false;
        for (const auto& iface : hal->ifaces) known |= iface.name == name;
        if (!known) hal->ifaces.push_back({hal, name});
    }

    hal->handles.clear();
    for (auto& iface : hal->ifaces) {
        for (const auto& name : names) {
            if (iface.name == name) {
                hal->handles.push_back(&iface);
                break;
            }
        }
    }
}

// A locally administered address of its own for every interface this
// library creates, derived from wlan0's, so that the interfaces can be up at
// once. The framework may set a random one later.
bool DeriveAddress(size_t slot, Address* addr) {
    Address base;
    if (!ReadAddress(kWlanIface, &base)) return false;
    *addr = base;
    // Bit 1: locally administered. Bits 2-3, never zero, tell the
    // interfaces apart from each other and from wlan0, even when wlan0's
    // own address is a locally administered one.
    (*addr)[0] = static_cast<uint8_t>((base[0] | 0x02) ^ (((slot % 3) + 1) << 2));
    return true;
}

wifi_error CreateIface(wifi_info* hal, const char* ifname, nl80211_iftype type) {
    Address addr;
    if (!DeriveAddress(hal->created.size(), &addr)) {
        ALOGE("Unable to read the address of %s", kWlanIface);
        return WIFI_ERROR_UNKNOWN;
    }
    int ret = Nl80211Request(
            hal, NL80211_CMD_NEW_INTERFACE, 0,
            [&](nl_msg* msg) {
                return nla_put_u32(msg, NL80211_ATTR_WIPHY, hal->wiphy) == 0 &&
                       nla_put_string(msg, NL80211_ATTR_IFNAME, ifname) == 0 &&
                       nla_put_u32(msg, NL80211_ATTR_IFTYPE, type) == 0 &&
                       nla_put(msg, NL80211_ATTR_MAC, addr.size(), addr.data()) == 0;
            },
            nullptr);
    if (ret) {
        ALOGE("Unable to create %s: %s", ifname, strerror(-ret));
        return ret == -EBUSY ? WIFI_ERROR_BUSY : WIFI_ERROR_UNKNOWN;
    }
    hal->created.push_back(ifname);
    ALOGI("Created %s", ifname);
    return WIFI_SUCCESS;
}

wifi_error DeleteIface(wifi_info* hal, const std::string& ifname) {
    unsigned int index = if_nametoindex(ifname.c_str());
    if (index) {
        int ret = Nl80211Request(
                hal, NL80211_CMD_DEL_INTERFACE, 0,
                [index](nl_msg* msg) {
                    return nla_put_u32(msg, NL80211_ATTR_IFINDEX, index) == 0;
                },
                nullptr);
        if (ret) {
            ALOGE("Unable to delete %s: %s", ifname.c_str(), strerror(-ret));
            return WIFI_ERROR_UNKNOWN;
        }
        ALOGI("Deleted %s", ifname.c_str());
    }
    for (auto it = hal->created.begin(); it != hal->created.end(); ++it) {
        if (*it == ifname) {
            hal->created.erase(it);
            break;
        }
    }
    return WIFI_SUCCESS;
}

// ---------------------------------------------------------------------------

wifi_error P30WaitForDriverReady() {
    // mac80211 creates wlan0 when the driver registers, which it does once
    // the factory data has been handed to it at boot.
    auto deadline = std::chrono::steady_clock::now() + kDriverReadyTimeout;
    while (!if_nametoindex(kWlanIface)) {
        if (std::chrono::steady_clock::now() > deadline) {
            ALOGE("%s did not appear", kWlanIface);
            return WIFI_ERROR_TIMED_OUT;
        }
        std::this_thread::sleep_for(kDriverReadyPoll);
    }
    return WIFI_SUCCESS;
}

wifi_error P30Initialize(wifi_handle* handle) {
    auto* hal = new wifi_info();

    if (!IfaceWiphy(kWlanIface, &hal->wiphy)) {
        ALOGE("%s is not a wireless interface", kWlanIface);
        delete hal;
        return WIFI_ERROR_NOT_AVAILABLE;
    }

    hal->sock = nl_socket_alloc();
    if (!hal->sock || genl_connect(hal->sock)) {
        ALOGE("Unable to open a generic netlink socket");
        if (hal->sock) nl_socket_free(hal->sock);
        delete hal;
        return WIFI_ERROR_UNKNOWN;
    }
    hal->nl80211 = genl_ctrl_resolve(hal->sock, NL80211_GENL_NAME);
    if (hal->nl80211 < 0) {
        ALOGE("No nl80211");
        nl_socket_free(hal->sock);
        delete hal;
        return WIFI_ERROR_NOT_AVAILABLE;
    }

    hal->stop_fd = eventfd(0, EFD_CLOEXEC);
    if (hal->stop_fd < 0) {
        ALOGE("eventfd: %s", strerror(errno));
        nl_socket_free(hal->sock);
        delete hal;
        return WIFI_ERROR_UNKNOWN;
    }

    // The P2P management interface of wpa_supplicant (wifi.direct.interface).
    WiphyInfo info;
    if (!GetWiphyInfo(hal, &info) && (info.iftypes & (1u << NL80211_IFTYPE_P2P_GO)) &&
        !if_nametoindex(kP2pIface))
        CreateIface(hal, kP2pIface, NL80211_IFTYPE_STATION);

    UpdateIfaces(hal);
    *handle = hal;
    ALOGI("Wi-Fi HAL up on phy%u", hal->wiphy);
    return WIFI_SUCCESS;
}

void P30EventLoop(wifi_handle handle) {
    // No asynchronous events to deliver: wait for wifi_cleanup().
    pollfd pfd = {handle->stop_fd, POLLIN, 0};
    while (TEMP_FAILURE_RETRY(poll(&pfd, 1, -1)) < 0) {
        ALOGE("poll: %s", strerror(errno));
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }

    wifi_cleaned_up_handler cleaned_up;
    {
        std::lock_guard<std::mutex> guard(handle->lock);
        // The interfaces this library added go away with Wi-Fi.
        while (!handle->created.empty()) {
            std::string name = handle->created.back();
            if (DeleteIface(handle, name) != WIFI_SUCCESS) handle->created.pop_back();
        }
        cleaned_up = handle->cleaned_up;
        nl_socket_free(handle->sock);
        close(handle->stop_fd);
    }
    if (cleaned_up) cleaned_up(handle);
    delete handle;
}

void P30Cleanup(wifi_handle handle, wifi_cleaned_up_handler handler) {
    std::lock_guard<std::mutex> guard(handle->lock);
    handle->cleaned_up = handler;
    uint64_t one = 1;
    if (TEMP_FAILURE_RETRY(write(handle->stop_fd, &one, sizeof(one))) != sizeof(one))
        ALOGE("Unable to stop the event loop: %s", strerror(errno));
}

wifi_error P30GetIfaces(wifi_handle handle, int* num, wifi_interface_handle** ifaces) {
    std::lock_guard<std::mutex> guard(handle->lock);
    UpdateIfaces(handle);
    *num = static_cast<int>(handle->handles.size());
    *ifaces = handle->handles.data();
    return WIFI_SUCCESS;
}

wifi_error P30GetIfaceName(wifi_interface_handle iface, char* name, size_t size) {
    if (!size) return WIFI_ERROR_INVALID_ARGS;
    strlcpy(name, iface->name.c_str(), size);
    return WIFI_SUCCESS;
}

wifi_error P30VirtualInterfaceCreate(wifi_handle handle, const char* ifname,
                                         wifi_interface_type type) {
    std::lock_guard<std::mutex> guard(handle->lock);
    // wlan0 and p2p0 exist already; the AIDL HAL asks for them too.
    if (if_nametoindex(ifname)) return WIFI_SUCCESS;

    switch (type) {
        case WIFI_INTERFACE_TYPE_STA:
            return CreateIface(handle, ifname, NL80211_IFTYPE_STATION);
        case WIFI_INTERFACE_TYPE_AP:
            return CreateIface(handle, ifname, NL80211_IFTYPE_AP);
        default:
            return WIFI_ERROR_NOT_SUPPORTED;
    }
}

wifi_error P30VirtualInterfaceDelete(wifi_handle handle, const char* ifname) {
    std::lock_guard<std::mutex> guard(handle->lock);
    for (const auto& name : handle->created) {
        if (name == ifname && strcmp(ifname, kP2pIface) != 0) return DeleteIface(handle, name);
    }
    // wlan0 belongs to the driver and p2p0 lives as long as Wi-Fi: they
    // stay, and are released all the same.
    return WIFI_SUCCESS;
}

wifi_error P30GetSupportedFeatureSet(wifi_interface_handle iface, feature_set* set) {
    WiphyInfo info;
    {
        std::lock_guard<std::mutex> guard(iface->hal->lock);
        if (GetWiphyInfo(iface->hal, &info)) return WIFI_ERROR_UNKNOWN;
    }

    feature_set f = 0;
    if (info.iftypes & (1u << NL80211_IFTYPE_STATION)) f |= WIFI_FEATURE_INFRA;
    if (!info.channels_5g.empty()) f |= WIFI_FEATURE_INFRA_5G;
    if ((info.iftypes & (1u << NL80211_IFTYPE_P2P_CLIENT)) &&
        (info.iftypes & (1u << NL80211_IFTYPE_P2P_GO)))
        f |= WIFI_FEATURE_P2P;
    if (info.iftypes & (1u << NL80211_IFTYPE_AP)) f |= WIFI_FEATURE_SOFT_AP;
    if (info.ap_sta) f |= WIFI_FEATURE_AP_STA;
    // GAS/ANQP frames go out through the supplicant's off-channel TX.
    if (info.offchannel_tx) f |= WIFI_FEATURE_HOTSPOT;
    if (info.tdls) f |= WIFI_FEATURE_TDLS;
    if (info.sched_scan) f |= WIFI_FEATURE_PNO;
    if (info.features & NL80211_FEATURE_SCAN_RANDOM_MAC_ADDR) f |= WIFI_FEATURE_SCAN_RAND;
    *set = f;
    return WIFI_SUCCESS;
}

wifi_error P30GetValidChannels(wifi_interface_handle iface, int band, int max,
                                   wifi_channel* channels, int* num) {
    WiphyInfo info;
    {
        std::lock_guard<std::mutex> guard(iface->hal->lock);
        if (GetWiphyInfo(iface->hal, &info)) return WIFI_ERROR_UNKNOWN;
    }

    *num = 0;
    auto add = [&](const std::vector<WiphyInfo::Channel>& list, bool non_dfs, bool dfs) {
        for (const auto& ch : list) {
            if (*num >= max) return;
            if ((ch.radar && dfs) || (!ch.radar && non_dfs))
                channels[(*num)++] = static_cast<wifi_channel>(ch.freq);
        }
    };
    if (band & WIFI_BAND_BG) add(info.channels_2g, true, true);
    add(info.channels_5g, band & WIFI_BAND_A, band & WIFI_BAND_A_DFS);
    return WIFI_SUCCESS;
}

wifi_error P30SetCountryCode(wifi_interface_handle iface, const char* code) {
    if (!code || strlen(code) != 2) return WIFI_ERROR_INVALID_ARGS;
    std::lock_guard<std::mutex> guard(iface->hal->lock);
    int ret = Nl80211Request(
            iface->hal, NL80211_CMD_REQ_SET_REG, 0,
            [code](nl_msg* msg) { return nla_put_string(msg, NL80211_ATTR_REG_ALPHA2, code) == 0; },
            nullptr);
    if (ret) {
        ALOGE("Unable to set the country to %s: %s", code, strerror(-ret));
        return WIFI_ERROR_UNKNOWN;
    }
    return WIFI_SUCCESS;
}

bool DriverInfo(wifi_interface_handle iface, ethtool_drvinfo* info) {
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    ifreq ifr = {};
    strlcpy(ifr.ifr_name, iface->name.c_str(), sizeof(ifr.ifr_name));
    *info = {};
    info->cmd = ETHTOOL_GDRVINFO;
    ifr.ifr_data = reinterpret_cast<char*>(info);
    int ret = ioctl(fd, SIOCETHTOOL, &ifr);
    close(fd);
    return ret == 0;
}

wifi_error P30GetDriverVersion(wifi_interface_handle iface, char* buffer, int size) {
    ethtool_drvinfo info;
    if (size <= 0 || !DriverInfo(iface, &info)) return WIFI_ERROR_UNKNOWN;
    snprintf(buffer, size, "%s %s", info.driver, info.version);
    return WIFI_SUCCESS;
}

wifi_error P30GetFirmwareVersion(wifi_interface_handle iface, char* buffer, int size) {
    ethtool_drvinfo info;
    if (size <= 0 || !DriverInfo(iface, &info)) return WIFI_ERROR_UNKNOWN;
    strlcpy(buffer, info.fw_version, size);
    return WIFI_SUCCESS;
}

}  // namespace

wifi_error init_wifi_vendor_hal_func_table(wifi_hal_fn* fn) {
    if (!fn) return WIFI_ERROR_UNKNOWN;
    fn->wifi_initialize = P30Initialize;
    fn->wifi_wait_for_driver_ready = P30WaitForDriverReady;
    fn->wifi_cleanup = P30Cleanup;
    fn->wifi_event_loop = P30EventLoop;
    fn->wifi_get_ifaces = P30GetIfaces;
    fn->wifi_get_iface_name = P30GetIfaceName;
    fn->wifi_virtual_interface_create = P30VirtualInterfaceCreate;
    fn->wifi_virtual_interface_delete = P30VirtualInterfaceDelete;
    fn->wifi_get_supported_feature_set = P30GetSupportedFeatureSet;
    fn->wifi_get_valid_channels = P30GetValidChannels;
    fn->wifi_set_country_code = P30SetCountryCode;
    fn->wifi_get_driver_version = P30GetDriverVersion;
    fn->wifi_get_firmware_version = P30GetFirmwareVersion;
    return WIFI_SUCCESS;
}
