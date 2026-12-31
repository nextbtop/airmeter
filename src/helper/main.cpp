// SPDX-License-Identifier: GPL-3.0-or-later
// Minimal privileged capture helper for AirMeter (libnl3 + libpcap, zero Qt).
// Sets up monitor mode on a validated nl80211 interface, locks exact channel & width,
// streams header-only 802.11+Radiotap records over stdout, and ALWAYS restores managed mode.

#include "airmeter/Version.hpp"
#include "backend/CaptureProtocol.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <linux/nl80211.h>
#include <memory>
#include <net/if.h>
#include <netlink/attr.h>
#include <netlink/errno.h>
#include <netlink/genl/ctrl.h>
#include <netlink/genl/genl.h>
#include <netlink/msg.h>
#include <netlink/netlink.h>
#include <netlink/socket.h>
#include <pcap/pcap.h>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

constexpr const char* kVirtualMonName = "airmon0";

volatile sig_atomic_t g_stopRequested = 0;

void handleStopSignal(int /*sig*/) noexcept {
    g_stopRequested = 1;
}

void ignoreSigpipe(int /*sig*/) noexcept {}

void installSignalHandlers() noexcept {
    struct sigaction sa{};
    sa.sa_handler = handleStopSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr);

    struct sigaction pipeSa{};
    pipeSa.sa_handler = ignoreSigpipe;
    sigemptyset(&pipeSa.sa_mask);
    pipeSa.sa_flags = 0;
    sigaction(SIGPIPE, &pipeSa, nullptr);
}

struct NlSockDeleter {
    void operator()(nl_sock* s) const noexcept {
        if (s != nullptr) {
            nl_socket_free(s);
        }
    }
};

struct NlMsgDeleter {
    void operator()(nl_msg* m) const noexcept {
        if (m != nullptr) {
            nlmsg_free(m);
        }
    }
};

struct NlCbDeleter {
    void operator()(nl_cb* c) const noexcept {
        if (c != nullptr) {
            nl_cb_put(c);
        }
    }
};

struct PcapDeleter {
    void operator()(pcap_t* p) const noexcept {
        if (p != nullptr) {
            pcap_close(p);
        }
    }
};

using NlSockPtr = std::unique_ptr<nl_sock, NlSockDeleter>;
using NlMsgPtr = std::unique_ptr<nl_msg, NlMsgDeleter>;
using NlCbPtr = std::unique_ptr<nl_cb, NlCbDeleter>;
using PcapPtr = std::unique_ptr<pcap_t, PcapDeleter>;

bool isValidIfaceName(std::string_view name) noexcept {
    if (name.empty() || name.size() >= IFNAMSIZ) {
        return false;
    }
    if (name.front() == '.' || name.front() == '-') {
        return false;
    }
    for (char ch : name) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool parsePositiveInt(const char* s, int minVal, int maxVal, int& out) noexcept {
    if (s == nullptr || s[0] == '\0') {
        return false;
    }
    char* end = nullptr;
    errno = 0;
    const long v = std::strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || v < minVal || v > maxVal) {
        return false;
    }
    out = static_cast<int>(v);
    return true;
}

bool setLinkUp(const std::string& ifName, bool up, std::string* errOut = nullptr) {
    const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (errOut != nullptr) {
            *errOut = std::string("socket(AF_INET) failed: ") + std::strerror(errno);
        }
        return false;
    }
    struct ifreq ifr{};
    std::strncpy(ifr.ifr_name, ifName.c_str(), IFNAMSIZ - 1);
    if (::ioctl(fd, SIOCGIFFLAGS, &ifr) < 0) {
        const int e = errno;
        ::close(fd);
        if (errOut != nullptr) {
            *errOut = "SIOCGIFFLAGS(" + ifName + ") failed: " + std::strerror(e);
        }
        return false;
    }
    if (up) {
        ifr.ifr_flags = static_cast<short>(ifr.ifr_flags | IFF_UP);
    } else {
        ifr.ifr_flags = static_cast<short>(ifr.ifr_flags & ~IFF_UP);
    }
    if (::ioctl(fd, SIOCSIFFLAGS, &ifr) < 0) {
        const int e = errno;
        ::close(fd);
        if (errOut != nullptr) {
            *errOut = "SIOCSIFFLAGS(" + ifName + ") failed: " + std::strerror(e);
        }
        return false;
    }
    ::close(fd);
    return true;
}

int nlErrCb(struct sockaddr_nl* /*nla*/, struct nlmsgerr* err, void* arg) {
    *static_cast<int*>(arg) = err->error;
    return NL_STOP;
}

int nlFinishCb(struct nl_msg* /*msg*/, void* arg) {
    *static_cast<int*>(arg) = 0;
    return NL_SKIP;
}

int nlAckCb(struct nl_msg* /*msg*/, void* arg) {
    *static_cast<int*>(arg) = 0;
    return NL_STOP;
}

struct IfaceQueryResult {
    bool found = false;
    std::uint32_t ifIndex = 0;
    std::uint32_t wiphyId = 0;
    std::uint32_t ifType = 0;
};

int ifaceQueryCb(struct nl_msg* msg, void* arg) {
    auto* res = static_cast<IfaceQueryResult*>(arg);
    auto* gnlh = static_cast<struct genlmsghdr*>(nlmsg_data(nlmsg_hdr(msg)));
    std::array<struct nlattr*, NL80211_ATTR_MAX + 1> tb{};
    if (nla_parse(tb.data(), NL80211_ATTR_MAX, genlmsg_attrdata(gnlh, 0), genlmsg_attrlen(gnlh, 0),
                  nullptr) < 0) {
        return NL_SKIP;
    }
    if (tb[NL80211_ATTR_IFINDEX] != nullptr && tb[NL80211_ATTR_WIPHY] != nullptr) {
        res->found = true;
        res->ifIndex = nla_get_u32(tb[NL80211_ATTR_IFINDEX]);
        res->wiphyId = nla_get_u32(tb[NL80211_ATTR_WIPHY]);
        if (tb[NL80211_ATTR_IFTYPE] != nullptr) {
            res->ifType = nla_get_u32(tb[NL80211_ATTR_IFTYPE]);
        }
    }
    return NL_OK;
}

int sendNlCmd(nl_sock* sock, nl_msg* msg, int (*validCb)(nl_msg*, void*) = nullptr,
              void* userData = nullptr) {
    NlCbPtr cb(nl_cb_alloc(NL_CB_DEFAULT));
    if (!cb) {
        return -NLE_NOMEM;
    }
    int err = 1;
    if (validCb != nullptr) {
        nl_cb_set(cb.get(), NL_CB_VALID, NL_CB_CUSTOM, validCb, userData);
    }
    nl_cb_err(cb.get(), NL_CB_CUSTOM, nlErrCb, &err);
    nl_cb_set(cb.get(), NL_CB_FINISH, NL_CB_CUSTOM, nlFinishCb, &err);
    nl_cb_set(cb.get(), NL_CB_ACK, NL_CB_CUSTOM, nlAckCb, &err);

    const int sent = nl_send_auto(sock, msg);
    if (sent < 0) {
        return sent;
    }
    while (err > 0) {
        const int rc = nl_recvmsgs(sock, cb.get());
        if (rc < 0) {
            if (rc == -NLE_INTR) {
                continue;
            }
            return rc;
        }
    }
    return err;
}

bool queryNl80211Interface(nl_sock* sock, int familyId, const std::string& ifName,
                           IfaceQueryResult& out) {
    const unsigned int idx = ::if_nametoindex(ifName.c_str());
    if (idx == 0U) {
        return false;
    }
    NlMsgPtr msg(nlmsg_alloc());
    if (!msg) {
        return false;
    }
    if (genlmsg_put(msg.get(), NL_AUTO_PORT, NL_AUTO_SEQ, familyId, 0, 0,
                    NL80211_CMD_GET_INTERFACE, 0) == nullptr) {
        return false;
    }
    if (nla_put_u32(msg.get(), NL80211_ATTR_IFINDEX, idx) < 0) {
        return false;
    }
    out = IfaceQueryResult{};
    return sendNlCmd(sock, msg.get(), ifaceQueryCb, &out) == 0 && out.found;
}

int deleteNl80211InterfaceByName(nl_sock* sock, int familyId, const std::string& ifName) {
    const unsigned int idx = ::if_nametoindex(ifName.c_str());
    if (idx == 0U) {
        return 0;
    }
    NlMsgPtr msg(nlmsg_alloc());
    if (!msg) {
        return -NLE_NOMEM;
    }
    if (genlmsg_put(msg.get(), NL_AUTO_PORT, NL_AUTO_SEQ, familyId, 0, 0,
                    NL80211_CMD_DEL_INTERFACE, 0) == nullptr) {
        return -NLE_NOMEM;
    }
    if (nla_put_u32(msg.get(), NL80211_ATTR_IFINDEX, idx) < 0) {
        return -NLE_NOMEM;
    }
    return sendNlCmd(sock, msg.get());
}

int setNl80211InterfaceType(nl_sock* sock, int familyId, std::uint32_t ifIndex,
                            std::uint32_t ifType) {
    NlMsgPtr msg(nlmsg_alloc());
    if (!msg) {
        return -NLE_NOMEM;
    }
    if (genlmsg_put(msg.get(), NL_AUTO_PORT, NL_AUTO_SEQ, familyId, 0, 0,
                    NL80211_CMD_SET_INTERFACE, 0) == nullptr) {
        return -NLE_NOMEM;
    }
    if (nla_put_u32(msg.get(), NL80211_ATTR_IFINDEX, ifIndex) < 0 ||
        nla_put_u32(msg.get(), NL80211_ATTR_IFTYPE, ifType) < 0) {
        return -NLE_NOMEM;
    }
    return sendNlCmd(sock, msg.get());
}

int addMonitorInterface(nl_sock* sock, int familyId, std::uint32_t wiphyId,
                        const std::string& monName, std::uint32_t& outIfIndex) {
    NlMsgPtr msg(nlmsg_alloc());
    if (!msg) {
        return -NLE_NOMEM;
    }
    if (genlmsg_put(msg.get(), NL_AUTO_PORT, NL_AUTO_SEQ, familyId, 0, 0,
                    NL80211_CMD_NEW_INTERFACE, 0) == nullptr) {
        return -NLE_NOMEM;
    }
    if (nla_put_u32(msg.get(), NL80211_ATTR_WIPHY, wiphyId) < 0 ||
        nla_put_string(msg.get(), NL80211_ATTR_IFNAME, monName.c_str()) < 0 ||
        nla_put_u32(msg.get(), NL80211_ATTR_IFTYPE, NL80211_IFTYPE_MONITOR) < 0) {
        return -NLE_NOMEM;
    }
    IfaceQueryResult res;
    const int rc = sendNlCmd(sock, msg.get(), ifaceQueryCb, &res);
    if (rc != 0) {
        return rc;
    }
    outIfIndex = res.found ? res.ifIndex : ::if_nametoindex(monName.c_str());
    return outIfIndex != 0U ? 0 : -ENODEV;
}

bool mapWidthCode(std::string_view code, std::uint32_t& nlWidth, int freqMHz,
                  int& center1MHz) noexcept {
    if (code == "HT20" || code == "20") {
        nlWidth = NL80211_CHAN_WIDTH_20;
        center1MHz = freqMHz;
        return true;
    }
    if (code == "HT40+") {
        nlWidth = NL80211_CHAN_WIDTH_40;
        if (center1MHz <= 0) {
            center1MHz = freqMHz + 10;
        }
        return true;
    }
    if (code == "HT40-") {
        nlWidth = NL80211_CHAN_WIDTH_40;
        if (center1MHz <= 0) {
            center1MHz = freqMHz - 10;
        }
        return true;
    }
    if (code == "80" || code == "80MHz") {
        nlWidth = NL80211_CHAN_WIDTH_80;
        return center1MHz > 0;
    }
    if (code == "160" || code == "160MHz") {
        nlWidth = NL80211_CHAN_WIDTH_160;
        return center1MHz > 0;
    }
#ifdef NL80211_CHAN_WIDTH_320
    if (code == "320" || code == "320MHz") {
        nlWidth = NL80211_CHAN_WIDTH_320;
        return center1MHz > 0;
    }
#endif
    return false;
}

int setMonitorChannel(nl_sock* sock, int familyId, std::uint32_t ifIndex, int freqMHz,
                      std::uint32_t nlWidth, int center1MHz) {
    NlMsgPtr msg(nlmsg_alloc());
    if (!msg) {
        return -NLE_NOMEM;
    }
    if (genlmsg_put(msg.get(), NL_AUTO_PORT, NL_AUTO_SEQ, familyId, 0, 0, NL80211_CMD_SET_CHANNEL,
                    0) == nullptr) {
        return -NLE_NOMEM;
    }
    if (nla_put_u32(msg.get(), NL80211_ATTR_IFINDEX, ifIndex) < 0 ||
        nla_put_u32(msg.get(), NL80211_ATTR_WIPHY_FREQ, static_cast<std::uint32_t>(freqMHz)) < 0 ||
        nla_put_u32(msg.get(), NL80211_ATTR_CHANNEL_WIDTH, nlWidth) < 0 ||
        nla_put_u32(msg.get(), NL80211_ATTR_CENTER_FREQ1,
                    static_cast<std::uint32_t>(center1MHz)) < 0) {
        return -NLE_NOMEM;
    }
    return sendNlCmd(sock, msg.get());
}

// Guaranteed RAII cleanup: removes virtual monitor interface and restores base interface to managed.
class MonitorGuard {
  public:
    MonitorGuard(nl_sock* sock, int familyId, std::string baseIface, std::uint32_t baseIfIndex)
        : m_sock(sock), m_familyId(familyId), m_baseIface(std::move(baseIface)),
          m_baseIfIndex(baseIfIndex) {}

    ~MonitorGuard() {
        restore();
    }

    MonitorGuard(const MonitorGuard&) = delete;
    MonitorGuard& operator=(const MonitorGuard&) = delete;

    void setVirtualCreated(bool created) noexcept {
        m_virtualCreated = created;
    }

    void restore() {
        if (m_restored || m_sock == nullptr || m_familyId < 0) {
            return;
        }
        m_restored = true;
        if (m_virtualCreated) {
            setLinkUp(kVirtualMonName, false);
            deleteNl80211InterfaceByName(m_sock, m_familyId, kVirtualMonName);
        }
        setLinkUp(m_baseIface, false);
        const std::uint32_t idx =
            m_baseIfIndex != 0U ? m_baseIfIndex : ::if_nametoindex(m_baseIface.c_str());
        if (idx != 0U) {
            setNl80211InterfaceType(m_sock, m_familyId, idx, NL80211_IFTYPE_STATION);
        }
        setLinkUp(m_baseIface, true);
        std::cerr << "STATUS:RESTORED iface=" << m_baseIface << '\n' << std::flush;
    }

  private:
    nl_sock* m_sock = nullptr;
    int m_familyId = -1;
    std::string m_baseIface;
    std::uint32_t m_baseIfIndex = 0;
    bool m_virtualCreated = false;
    bool m_restored = false;
};

bool writeAll(int fd, const std::uint8_t* data, std::size_t len) noexcept {
    std::size_t written = 0;
    while (written < len) {
        const ssize_t rc = ::write(fd, data + written, len - written);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (rc == 0) {
            return false;
        }
        written += static_cast<std::size_t>(rc);
    }
    return true;
}

struct DispatchContext {
    bool writeFailed = false;
};

void onPcapPacket(u_char* user, const struct pcap_pkthdr* hdr, const u_char* bytes) {
    auto* ctx = reinterpret_cast<DispatchContext*>(user);
    if (ctx->writeFailed || g_stopRequested != 0 || hdr == nullptr || bytes == nullptr) {
        return;
    }
    if (hdr->caplen < 8U) {
        return;
    }

    const std::uint16_t rtLen = static_cast<std::uint16_t>(
        static_cast<unsigned>(bytes[2]) | (static_cast<unsigned>(bytes[3]) << 8U));
    if (rtLen < 8U || rtLen > hdr->caplen) {
        return;
    }

    std::uint16_t sendLen =
        static_cast<std::uint16_t>(std::min<bpf_u_int32>(hdr->caplen, airmeter::kMaxHelperPayloadBytes));

    // Header-only privacy & performance slice:
    // - Skip 802.11 Control frames (ACK, BlockAck, RTS/CTS) entirely.
    // - Keep only Beacon (0/8) and ProbeResp (0/5) Management frames (up to 512 B for IEs).
    // - Keep only Data (2/0) and QoS Data (2/8), trimming strictly to Radiotap + 40 B header
    //   so ZERO encrypted payload bytes cross stdout while wireLen preserves exact frame size.
    if (static_cast<std::size_t>(rtLen) + 2U <= hdr->caplen) {
        const std::uint8_t fc0 = bytes[rtLen];
        const std::uint8_t ftype = static_cast<std::uint8_t>((fc0 >> 2U) & 0x03U);
        const std::uint8_t subtype = static_cast<std::uint8_t>((fc0 >> 4U) & 0x0FU);
        if (ftype == 1U) {
            return;
        }
        if (ftype == 0U && subtype != 8U && subtype != 5U) {
            return;
        }
        if (ftype == 2U) {
            if (subtype != 0U && subtype != 8U) {
                return;
            }
            const std::uint32_t headerSlice = static_cast<std::uint32_t>(rtLen) + 40U;
            sendLen = static_cast<std::uint16_t>(
                std::min<std::uint32_t>(sendLen, headerSlice));
        }
    }

    airmeter::CaptureFrameHeader fh;
    fh.magic = airmeter::kCaptureFrameMagic;
    fh.tvSec = static_cast<std::int64_t>(hdr->ts.tv_sec);
    fh.tvUsec = static_cast<std::uint32_t>(hdr->ts.tv_usec);
    fh.wireLen = static_cast<std::uint32_t>(hdr->len);
    fh.capLen = sendLen;
    fh.flags = airmeter::kCaptureFlagPacket;

    std::array<std::uint8_t, airmeter::kCaptureFrameHeaderSize> rawHdr{};
    airmeter::encodeCaptureFrameHeader(fh, rawHdr.data());

    if (!writeAll(STDOUT_FILENO, rawHdr.data(), rawHdr.size()) ||
        !writeAll(STDOUT_FILENO, bytes, sendLen)) {
        ctx->writeFailed = true;
        g_stopRequested = 1;
    }
}

bool sendStatsRecord(pcap_t* pcap) {
    struct pcap_stat ps{};
    if (pcap_stats(pcap, &ps) != 0) {
        return true;
    }
    airmeter::CaptureFrameHeader fh;
    fh.magic = airmeter::kCaptureFrameMagic;
    fh.capLen = static_cast<std::uint16_t>(airmeter::kCaptureStatsPayloadSize);
    fh.flags = airmeter::kCaptureFlagStats;

    airmeter::CaptureStatsPayload payload;
    payload.packetsReceived = ps.ps_recv;
    payload.packetsDropped = ps.ps_drop + ps.ps_ifdrop;

    std::array<std::uint8_t, airmeter::kCaptureFrameHeaderSize + airmeter::kCaptureStatsPayloadSize>
        buf{};
    airmeter::encodeCaptureFrameHeader(fh, buf.data());
    airmeter::encodeCaptureStatsPayload(payload, buf.data() + airmeter::kCaptureFrameHeaderSize);
    return writeAll(STDOUT_FILENO, buf.data(), buf.size());
}

void printUsage() {
    std::cerr << "Usage:\n"
              << "  " << airmeter::kHelperBinaryName
              << " capture <iface> <freq_mhz> <width_code> <center1_mhz> <duration_sec>\n"
              << "  " << airmeter::kHelperBinaryName << " restore <iface>\n"
              << "  " << airmeter::kHelperBinaryName << " --version\n";
}

} // namespace

int main(int argc, char* argv[]) {
    installSignalHandlers();

    if (argc == 2 && std::string_view(argv[1]) == "--version") {
        std::cout << airmeter::kHelperBinaryName << ' ' << airmeter::kAppVersion << '\n';
        return 0;
    }

    if (argc < 3) {
        printUsage();
        return 2;
    }

    const std::string_view mode(argv[1]);
    const std::string iface(argv[2]);
    if (!isValidIfaceName(iface)) {
        std::cerr << "ERROR: Invalid wireless interface name.\n";
        return 2;
    }

    NlSockPtr sock(nl_socket_alloc());
    if (!sock || genl_connect(sock.get()) < 0) {
        std::cerr << "ERROR: Failed to connect to generic netlink (nl80211).\n";
        return 3;
    }
    const int familyId = genl_ctrl_resolve(sock.get(), "nl80211");
    if (familyId < 0) {
        std::cerr << "ERROR: Linux nl80211 kernel family unavailable.\n";
        return 3;
    }

    IfaceQueryResult baseInfo;
    if (!queryNl80211Interface(sock.get(), familyId, iface, baseInfo)) {
        std::cerr << "ERROR: Wireless interface '" << iface << "' was not found in nl80211.\n";
        return 4;
    }

    if (mode == "restore") {
        deleteNl80211InterfaceByName(sock.get(), familyId, kVirtualMonName);
        deleteNl80211InterfaceByName(sock.get(), familyId, "mon0");
        setLinkUp(iface, false);
        setNl80211InterfaceType(sock.get(), familyId, baseInfo.ifIndex, NL80211_IFTYPE_STATION);
        setLinkUp(iface, true);
        std::cerr << "STATUS:RESTORED iface=" << iface << '\n' << std::flush;
        return 0;
    }

    if (mode != "capture" || argc != 7) {
        printUsage();
        return 2;
    }

    int freqMHz = 0;
    int center1MHz = 0;
    int durationSec = 0;
    const std::string widthCode(argv[4]);
    std::uint32_t nlWidth = NL80211_CHAN_WIDTH_20;

    if (!parsePositiveInt(argv[3], 2400, 7125, freqMHz) ||
        !parsePositiveInt(argv[5], 0, 7125, center1MHz) ||
        !parsePositiveInt(argv[6], 0, 86400, durationSec) ||
        !mapWidthCode(widthCode, nlWidth, freqMHz, center1MHz)) {
        std::cerr << "ERROR: Invalid frequency, channel width, center frequency, or duration.\n";
        return 2;
    }

    MonitorGuard guard(sock.get(), familyId, iface, baseInfo.ifIndex);

    // Clean any stale virtual monitor interfaces first.
    deleteNl80211InterfaceByName(sock.get(), familyId, kVirtualMonName);

    std::string errStr;
    if (!setLinkUp(iface, false, &errStr)) {
        std::cerr << "ERROR: Failed to bring " << iface << " down: " << errStr << '\n';
        return 5;
    }
    setNl80211InterfaceType(sock.get(), familyId, baseInfo.ifIndex, NL80211_IFTYPE_STATION);

    // Strategy 1 (preferred, required for Intel iwlwifi): dedicated virtual monitor interface airmon0.
    // Strategy 2 (automatic fallback for USB drivers rejecting virtual interfaces): in-place monitor mode.
    std::string captureIface = kVirtualMonName;
    std::uint32_t captureIfIndex = 0;
    const int addRc = addMonitorInterface(sock.get(), familyId, baseInfo.wiphyId, kVirtualMonName,
                                          captureIfIndex);
    if (addRc == 0 && captureIfIndex != 0U) {
        guard.setVirtualCreated(true);
        std::cerr << "STATUS:MON_MODE mode=virtual iface=" << captureIface << '\n' << std::flush;
    } else {
        std::cerr << "STATUS:MON_FALLBACK reason=" << nl_geterror(addRc) << '\n' << std::flush;
        const int setRc =
            setNl80211InterfaceType(sock.get(), familyId, baseInfo.ifIndex, NL80211_IFTYPE_MONITOR);
        if (setRc != 0) {
            std::cerr << "ERROR: Adapter '" << iface
                      << "' rejected monitor mode: " << nl_geterror(setRc) << '\n';
            return 6;
        }
        captureIface = iface;
        captureIfIndex = baseInfo.ifIndex;
        std::cerr << "STATUS:MON_MODE mode=inplace iface=" << captureIface << '\n' << std::flush;
    }

    if (!setLinkUp(captureIface, true, &errStr)) {
        std::cerr << "ERROR: Failed to bring monitor interface '" << captureIface
                  << "' up: " << errStr << '\n';
        return 7;
    }

    const int chanRc =
        setMonitorChannel(sock.get(), familyId, captureIfIndex, freqMHz, nlWidth, center1MHz);
    if (chanRc != 0) {
        std::cerr << "ERROR: Failed to lock channel " << freqMHz << " MHz (" << widthCode
                  << ", center " << center1MHz << " MHz): " << nl_geterror(chanRc) << '\n';
        return 8;
    }

    char pcapErr[PCAP_ERRBUF_SIZE]{};
    PcapPtr pcap(pcap_create(captureIface.c_str(), pcapErr));
    if (!pcap) {
        std::cerr << "ERROR: pcap_create failed: " << pcapErr << '\n';
        return 9;
    }
    if (pcap_set_snaplen(pcap.get(), static_cast<int>(airmeter::kMaxHelperPayloadBytes)) != 0 ||
        pcap_set_promisc(pcap.get(), 1) != 0 || pcap_set_timeout(pcap.get(), 100) != 0 ||
        pcap_set_immediate_mode(pcap.get(), 1) != 0) {
        std::cerr << "ERROR: Failed to configure libpcap capture parameters.\n";
        return 9;
    }
    if (pcap_set_buffer_size(pcap.get(), 16 * 1024 * 1024) != 0) {
        std::cerr << "STATUS:WARN could not set 16MB pcap buffer; using kernel default\n"
                  << std::flush;
    }

    const int actRc = pcap_activate(pcap.get());
    if (actRc < 0) {
        std::cerr << "ERROR: pcap_activate failed: " << pcap_geterr(pcap.get()) << '\n';
        return 9;
    }

    if (pcap_datalink(pcap.get()) != DLT_IEEE802_11_RADIO) {
        if (pcap_set_datalink(pcap.get(), DLT_IEEE802_11_RADIO) != 0) {
            std::cerr << "ERROR: Monitor interface did not provide Radiotap headers (DLT="
                      << pcap_datalink(pcap.get()) << ").\n";
            return 10;
        }
    }

    if (pcap_setnonblock(pcap.get(), 1, pcapErr) != 0) {
        std::cerr << "ERROR: pcap_setnonblock failed: " << pcapErr << '\n';
        return 10;
    }

    const int pcapFd = pcap_get_selectable_fd(pcap.get());
    if (pcapFd < 0) {
        std::cerr << "ERROR: pcap_get_selectable_fd failed.\n";
        return 10;
    }

    // Watch STDIN for EOF if connected to a pipe or socket (unprivileged app Stop/close/crash).
    struct stat stdinStat{};
    const bool watchStdin =
        (::fstat(STDIN_FILENO, &stdinStat) == 0) &&
        (S_ISFIFO(stdinStat.st_mode) || S_ISSOCK(stdinStat.st_mode));

    std::cerr << "STATUS:READY iface=" << captureIface << " freq=" << freqMHz
              << " width=" << widthCode << " center=" << center1MHz << '\n'
              << std::flush;

    const auto startTime = std::chrono::steady_clock::now();
    auto lastStatsTime = startTime;
    DispatchContext dispatchCtx;

    while (g_stopRequested == 0 && !dispatchCtx.writeFailed) {
        const auto now = std::chrono::steady_clock::now();
        if (durationSec > 0) {
            const auto elapsedMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(now - startTime).count();
            if (elapsedMs >= static_cast<std::int64_t>(durationSec) * 1000) {
                break;
            }
        }

        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastStatsTime).count() >=
            1000) {
            lastStatsTime = now;
            if (!sendStatsRecord(pcap.get())) {
                break;
            }
        }

        std::array<struct pollfd, 2> fds{};
        nfds_t nfds = 1;
        fds[0].fd = pcapFd;
        fds[0].events = POLLIN;
        if (watchStdin) {
            fds[1].fd = STDIN_FILENO;
            fds[1].events = POLLIN;
            nfds = 2;
        }

        const int prc = ::poll(fds.data(), nfds, 100);
        if (prc < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        if (watchStdin && (fds[1].revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
            break;
        }
        if (watchStdin && (fds[1].revents & POLLIN) != 0) {
            std::array<char, 64> tmp{};
            const ssize_t r = ::read(STDIN_FILENO, tmp.data(), tmp.size());
            if (r <= 0) {
                break; // Parent closed stdin -> clean immediate stop!
            }
        }

        if ((fds[0].revents & (POLLERR | POLLNVAL)) != 0) {
            std::cerr << "ERROR: Monitor interface was removed or went down.\n";
            break;
        }
        if ((fds[0].revents & POLLIN) != 0) {
            const int drc =
                pcap_dispatch(pcap.get(), 256, onPcapPacket, reinterpret_cast<u_char*>(&dispatchCtx));
            if (drc == PCAP_ERROR) {
                std::cerr << "ERROR: pcap_dispatch failed: " << pcap_geterr(pcap.get()) << '\n';
                break;
            }
        }
    }

    sendStatsRecord(pcap.get());
    pcap.reset();    // Close pcap handle BEFORE removing monitor interface!
    guard.restore(); // Always delete airmon0 & restore managed mode on base interface.
    return 0;
}
