// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstring>

namespace airmeter {

// Compact little-endian framing protocol streamed on stdout from airmeter-capture-helper
// to the unprivileged airmeter process.
inline constexpr std::uint32_t kCaptureFrameMagic = 0x414D5031U; // "AMP1"
inline constexpr std::uint16_t kCaptureFlagPacket = 0x0000U;
inline constexpr std::uint16_t kCaptureFlagStats = 0x0001U;
inline constexpr std::uint16_t kMaxHelperPayloadBytes = 512U;

struct CaptureFrameHeader {
    std::uint32_t magic = kCaptureFrameMagic;
    std::int64_t tvSec = 0;
    std::uint32_t tvUsec = 0;
    std::uint32_t wireLen = 0;
    std::uint16_t capLen = 0;
    std::uint16_t flags = kCaptureFlagPacket;
};

inline constexpr std::size_t kCaptureFrameHeaderSize = 24U;

struct CaptureStatsPayload {
    std::uint32_t packetsReceived = 0;
    std::uint32_t packetsDropped = 0;
};

inline constexpr std::size_t kCaptureStatsPayloadSize = 8U;

inline void encodeCaptureFrameHeader(const CaptureFrameHeader& hdr, std::uint8_t* out) noexcept {
    auto writeLe16 = [](std::uint8_t* p, std::uint16_t v) {
        p[0] = static_cast<std::uint8_t>(v & 0xFFU);
        p[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    };
    auto writeLe32 = [](std::uint8_t* p, std::uint32_t v) {
        p[0] = static_cast<std::uint8_t>(v & 0xFFU);
        p[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
        p[2] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
        p[3] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
    };
    auto writeLe64 = [](std::uint8_t* p, std::uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            p[i] = static_cast<std::uint8_t>((v >> static_cast<unsigned>(i * 8)) & 0xFFU);
        }
    };

    writeLe32(out + 0, hdr.magic);
    writeLe64(out + 4, static_cast<std::uint64_t>(hdr.tvSec));
    writeLe32(out + 12, hdr.tvUsec);
    writeLe32(out + 16, hdr.wireLen);
    writeLe16(out + 20, hdr.capLen);
    writeLe16(out + 22, hdr.flags);
}

inline bool decodeCaptureFrameHeader(const std::uint8_t* in, CaptureFrameHeader& hdr) noexcept {
    auto readLe16 = [](const std::uint8_t* p) -> std::uint16_t {
        return static_cast<std::uint16_t>(static_cast<unsigned>(p[0]) |
                                          (static_cast<unsigned>(p[1]) << 8U));
    };
    auto readLe32 = [](const std::uint8_t* p) -> std::uint32_t {
        return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8U) |
               (static_cast<std::uint32_t>(p[2]) << 16U) |
               (static_cast<std::uint32_t>(p[3]) << 24U);
    };
    auto readLe64 = [](const std::uint8_t* p) -> std::uint64_t {
        std::uint64_t v = 0;
        for (int i = 0; i < 8; ++i) {
            v |= (static_cast<std::uint64_t>(p[i]) << static_cast<unsigned>(i * 8));
        }
        return v;
    };

    hdr.magic = readLe32(in + 0);
    if (hdr.magic != kCaptureFrameMagic) {
        return false;
    }
    hdr.tvSec = static_cast<std::int64_t>(readLe64(in + 4));
    hdr.tvUsec = readLe32(in + 12);
    hdr.wireLen = readLe32(in + 16);
    hdr.capLen = readLe16(in + 20);
    hdr.flags = readLe16(in + 22);
    return hdr.capLen <= kMaxHelperPayloadBytes;
}

inline void encodeCaptureStatsPayload(const CaptureStatsPayload& st, std::uint8_t* out) noexcept {
    out[0] = static_cast<std::uint8_t>(st.packetsReceived & 0xFFU);
    out[1] = static_cast<std::uint8_t>((st.packetsReceived >> 8U) & 0xFFU);
    out[2] = static_cast<std::uint8_t>((st.packetsReceived >> 16U) & 0xFFU);
    out[3] = static_cast<std::uint8_t>((st.packetsReceived >> 24U) & 0xFFU);
    out[4] = static_cast<std::uint8_t>(st.packetsDropped & 0xFFU);
    out[5] = static_cast<std::uint8_t>((st.packetsDropped >> 8U) & 0xFFU);
    out[6] = static_cast<std::uint8_t>((st.packetsDropped >> 16U) & 0xFFU);
    out[7] = static_cast<std::uint8_t>((st.packetsDropped >> 24U) & 0xFFU);
}

inline CaptureStatsPayload decodeCaptureStatsPayload(const std::uint8_t* in) noexcept {
    CaptureStatsPayload st;
    st.packetsReceived = static_cast<std::uint32_t>(in[0]) |
                         (static_cast<std::uint32_t>(in[1]) << 8U) |
                         (static_cast<std::uint32_t>(in[2]) << 16U) |
                         (static_cast<std::uint32_t>(in[3]) << 24U);
    st.packetsDropped = static_cast<std::uint32_t>(in[4]) |
                        (static_cast<std::uint32_t>(in[5]) << 8U) |
                        (static_cast<std::uint32_t>(in[6]) << 16U) |
                        (static_cast<std::uint32_t>(in[7]) << 24U);
    return st;
}

} // namespace airmeter
