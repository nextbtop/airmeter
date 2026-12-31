// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/parser/Dot11Parser.hpp"

#include "core/parser/RadiotapParser.hpp"

#include <algorithm>
#include <array>

namespace airmeter {

namespace {

// Approximate per-MPDU protocol overhead above user/Speedtest payload:
// WPA2/3 CCMP (16 B) + LLC/SNAP (8 B) + IPv4+TCP (40 B) = 64 B (+ 24/26 B MAC + 0/4 B FCS).
constexpr std::uint32_t kCryptoLlcTransportOverhead = 16U + 8U + 40U;

inline std::uint16_t readLe16(std::span<const std::uint8_t> data, std::size_t off) noexcept {
    return static_cast<std::uint16_t>(static_cast<unsigned>(data[off]) |
                                      (static_cast<unsigned>(data[off + 1]) << 8U));
}

QString formatMacBytes(std::span<const std::uint8_t> bytes, std::size_t off) {
    static constexpr std::array<char, 16> kHex = {
        '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', 'E', 'F',
    };
    QString out;
    out.reserve(17);
    for (std::size_t i = 0; i < 6U; ++i) {
        if (i > 0U) {
            out.append(u':');
        }
        const std::uint8_t b = bytes[off + i];
        out.append(QLatin1Char(kHex[(b >> 4U) & 0x0FU]));
        out.append(QLatin1Char(kHex[b & 0x0FU]));
    }
    return out;
}

bool isUnicastMacBytes(std::span<const std::uint8_t> bytes, std::size_t off) noexcept {
    const std::uint8_t first = bytes[off];
    if ((first & 0x01U) != 0U) {
        return false; // Broadcast or multicast
    }
    bool allZero = true;
    for (std::size_t i = 0; i < 6U; ++i) {
        if (bytes[off + i] != 0U) {
            allZero = false;
            break;
        }
    }
    return !allZero;
}

void parseBeaconManagementIes(std::span<const std::uint8_t> dot11, ParsedPacket& pkt) {
    // 24-byte management header + 12-byte fixed fields (timestamp, beacon interval, capability).
    constexpr std::size_t kIeStart = 36U;
    if (dot11.size() <= kIeStart) {
        return;
    }

    std::size_t pos = kIeStart;
    while (pos + 2U <= dot11.size()) {
        const std::uint8_t id = dot11[pos];
        const std::size_t len = dot11[pos + 1U];
        pos += 2U;
        if (pos + len > dot11.size()) {
            break;
        }

        if (id == 0U && len > 0U && len <= 32U && pkt.ssid.isEmpty()) {
            bool allZero = true;
            for (std::size_t i = 0; i < len; ++i) {
                if (dot11[pos + i] != 0U) {
                    allZero = false;
                    break;
                }
            }
            if (!allZero) {
                pkt.ssid = QString::fromUtf8(reinterpret_cast<const char*>(dot11.data() + pos),
                                             static_cast<qsizetype>(len));
            }
        } else if (id == 11U && len >= 5U) {
            // IEEE 802.11e BSS Load IE: bytes [0..1] station count, byte [2] channel utilization.
            const std::uint8_t cuRaw = dot11[pos + 2U];
            pkt.bssLoadPct = static_cast<double>(cuRaw) * 100.0 / 255.0;
        }

        pos += len;
    }
}

bool hasEapolLlcSnap(std::span<const std::uint8_t> dot11, std::size_t payloadOffset) noexcept {
    // Unencrypted 802.1X / EAPOL LLC-SNAP header: AA AA 03 00 00 00 88 8E
    if (payloadOffset + 8U > dot11.size()) {
        return false;
    }
    return dot11[payloadOffset + 0U] == 0xAAU && dot11[payloadOffset + 1U] == 0xAAU &&
           dot11[payloadOffset + 2U] == 0x03U && dot11[payloadOffset + 3U] == 0x00U &&
           dot11[payloadOffset + 4U] == 0x00U && dot11[payloadOffset + 5U] == 0x00U &&
           dot11[payloadOffset + 6U] == 0x88U && dot11[payloadOffset + 7U] == 0x8EU;
}

} // namespace

ParsedPacket parseRadiotapDot11Frame(double timestampSec, std::uint32_t wireLen,
                                     std::span<const std::uint8_t> capturedBytes) {
    ParsedPacket pkt;
    pkt.timestampSec = timestampSec;

    const RadiotapInfo rt = parseRadiotap(capturedBytes);
    if (!rt.valid) {
        return pkt;
    }

    pkt.valid = true;
    pkt.rssiDbm = rt.signalDbm;
    pkt.phyRateMbps = rt.dataRateMbps;

    if (rt.badFcs) {
        pkt.badFcs = true;
        return pkt;
    }

    const std::size_t rtLen = rt.headerLength;
    if (rtLen >= capturedBytes.size()) {
        return pkt;
    }

    const std::span<const std::uint8_t> dot11 = capturedBytes.subspan(rtLen);
    if (dot11.size() < 24U) {
        return pkt;
    }

    const std::uint16_t fc = readLe16(dot11, 0U);
    const std::uint8_t version = static_cast<std::uint8_t>(fc & 0x0003U);
    if (version != 0U) {
        return pkt;
    }

    const std::uint8_t frameType = static_cast<std::uint8_t>((fc >> 2U) & 0x03U);
    const std::uint8_t subtype = static_cast<std::uint8_t>((fc >> 4U) & 0x0FU);
    const bool toDs = (fc & 0x0100U) != 0U;
    const bool fromDs = (fc & 0x0200U) != 0U;
    const bool retry = (fc & 0x0800U) != 0U;
    const bool protectedFrame = (fc & 0x4000U) != 0U;
    const bool orderBit = (fc & 0x8000U) != 0U;

    pkt.subtype = subtype;
    pkt.retry = retry;

    // Management Beacon (type 0, subtype 8) or Probe Response (type 0, subtype 5)
    if (frameType == 0U && (subtype == 8U || subtype == 5U)) {
        pkt.kind = (subtype == 8U) ? FrameKind::Beacon : FrameKind::ProbeResponse;
        pkt.bssid = formatMacBytes(dot11, 16U); // Addr3 = BSSID in Mgmt frames
        parseBeaconManagementIes(dot11, pkt);
        return pkt;
    }

    // Count ONLY payload-carrying Data (subtype 0) and QoS Data (subtype 8) frames.
    if (frameType != 2U || (subtype != 0U && subtype != 8U)) {
        return pkt;
    }

    // Ignore IBSS (0,0) and WDS 4-address (1,1) frames.
    if (toDs == fromDs) {
        return pkt;
    }

    std::size_t macHdrLen = 24U;
    if (subtype == 8U) {
        if (dot11.size() < 26U) {
            return pkt;
        }
        const std::uint16_t qosCtrl = readLe16(dot11, 24U);
        pkt.tid = static_cast<std::uint8_t>(qosCtrl & 0x000FU);
        macHdrLen = 26U;
        if (orderBit) {
            macHdrLen += 4U; // HT Control field
        }
    }

    // Account for optional Radiotap DATAPAD padding between 802.11 header and payload.
    std::size_t payloadOffset = macHdrLen;
    if (rt.dataPad && (payloadOffset % 4U) != 0U) {
        payloadOffset += (4U - (payloadOffset % 4U));
    }

    // Strict EAPOL exclusion: drop unencrypted 802.1X handshake frames.
    if (!protectedFrame && hasEapolLlcSnap(dot11, payloadOffset)) {
        pkt.isEapol = true;
        return pkt;
    }

    const std::uint16_t seqCtrl = readLe16(dot11, 22U);
    pkt.seq = static_cast<std::uint16_t>((seqCtrl >> 4U) & 0x0FFFU);
    pkt.hasSeq = true;

    const std::uint32_t effectiveWireLen =
        std::max<std::uint32_t>(wireLen, static_cast<std::uint32_t>(capturedBytes.size()));
    const std::uint32_t airBytes =
        (effectiveWireLen > rtLen) ? (effectiveWireLen - static_cast<std::uint32_t>(rtLen)) : 0U;
    const std::uint32_t fcsLen = rt.hasFcs ? 4U : 0U;
    const std::uint32_t overhead =
        static_cast<std::uint32_t>(macHdrLen) + fcsLen + kCryptoLlcTransportOverhead;
    const std::uint32_t estBytes = (airBytes > overhead) ? (airBytes - overhead) : 0U;

    pkt.airBytes = airBytes;
    pkt.estBytes = estBytes;

    if (fromDs && !toDs) {
        // Download (AP -> Client): Addr1 = RA (Client), Addr2 = TA/BSSID (AP)
        if (!isUnicastMacBytes(dot11, 4U)) {
            return pkt;
        }
        pkt.bssid = formatMacBytes(dot11, 10U);
        pkt.clientMac = formatMacBytes(dot11, 4U);
        if (pkt.clientMac == pkt.bssid) {
            return pkt;
        }
        pkt.kind = FrameKind::DataDownlink;
    } else if (toDs && !fromDs) {
        // Upload (Client -> AP): Addr1 = RA/BSSID (AP), Addr2 = TA (Client)
        if (!isUnicastMacBytes(dot11, 10U)) {
            return pkt;
        }
        pkt.bssid = formatMacBytes(dot11, 4U);
        pkt.clientMac = formatMacBytes(dot11, 10U);
        if (pkt.clientMac == pkt.bssid) {
            return pkt;
        }
        pkt.kind = FrameKind::DataUplink;
    }

    return pkt;
}

} // namespace airmeter
