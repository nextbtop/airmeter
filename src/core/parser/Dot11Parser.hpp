// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <cstdint>
#include <optional>
#include <span>

namespace airmeter {

enum class FrameKind : std::uint8_t {
    Ignored = 0,
    Beacon,
    ProbeResponse,
    DataDownlink, // AP -> Client (FromDS=1, ToDS=0)
    DataUplink,   // Client -> AP (ToDS=1, FromDS=0)
};

struct ParsedPacket {
    bool valid = false;
    bool badFcs = false;
    bool isEapol = false;

    double timestampSec = 0.0;
    FrameKind kind = FrameKind::Ignored;

    QString bssid;     // Normalized uppercase AA:BB:CC:DD:EE:FF
    QString clientMac; // Normalized uppercase (for DataDownlink / DataUplink)
    QString ssid;      // Populated on Beacon / ProbeResponse when non-hidden

    std::uint8_t subtype = 0;
    std::uint16_t seq = 0;
    std::uint8_t tid = 0;
    bool hasSeq = false;
    bool retry = false;

    std::uint32_t airBytes = 0; // wireLen - radiotapLen
    std::uint32_t estBytes = 0; // airBytes - (MAC + FCS + CCMP/LLC/IP/TCP overhead)

    std::optional<double> rssiDbm;
    std::optional<double> phyRateMbps;
    std::optional<double> bssLoadPct;
};

// Header-only 802.11 + Radiotap parser (never decrypts payloads, excludes EAPOL & bad-FCS).
[[nodiscard]] ParsedPacket parseRadiotapDot11Frame(double timestampSec, std::uint32_t wireLen,
                                                   std::span<const std::uint8_t> capturedBytes);

} // namespace airmeter
