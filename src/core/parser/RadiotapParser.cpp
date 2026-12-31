// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/parser/RadiotapParser.hpp"

#include <array>

namespace airmeter {

namespace {

inline std::uint16_t readLe16(std::span<const std::uint8_t> data, std::size_t off) noexcept {
    return static_cast<std::uint16_t>(static_cast<unsigned>(data[off]) |
                                      (static_cast<unsigned>(data[off + 1]) << 8U));
}

inline std::uint32_t readLe32(std::span<const std::uint8_t> data, std::size_t off) noexcept {
    return static_cast<std::uint32_t>(data[off]) |
           (static_cast<std::uint32_t>(data[off + 1]) << 8U) |
           (static_cast<std::uint32_t>(data[off + 2]) << 16U) |
           (static_cast<std::uint32_t>(data[off + 3]) << 24U);
}

inline std::size_t alignUp(std::size_t offset, std::size_t align) noexcept {
    if (align <= 1U) {
        return offset;
    }
    const std::size_t rem = offset % align;
    return rem == 0U ? offset : (offset + (align - rem));
}

int vhtBandwidthToMHz(std::uint8_t bwCode) noexcept {
    switch (bwCode & 0x1FU) {
    case 1:  // 40
    case 5:  // 40L
    case 6:  // 40U
    case 14: // 40LL
    case 15: // 40LU
    case 16: // 40UL
    case 17: // 40UU
        return 40;
    case 4:  // 80
    case 12: // 80L
    case 13: // 80U
        return 80;
    case 11: // 160
        return 160;
    default: // 0 (20) and 20 sub-bands
        return 20;
    }
}

struct FieldSpec {
    std::size_t size;
    std::size_t align;
};

// Standard Radiotap namespace (word 0, bits 0..23) field sizes and alignments.
constexpr std::array<FieldSpec, 24> kRadiotapFields = {{
    {8, 8},  // 0: TSFT
    {1, 1},  // 1: FLAGS
    {1, 1},  // 2: RATE
    {4, 2},  // 3: CHANNEL
    {2, 2},  // 4: FHSS
    {1, 1},  // 5: DBM_ANTSIGNAL
    {1, 1},  // 6: DBM_ANTNOISE
    {2, 2},  // 7: LOCK_QUALITY
    {2, 2},  // 8: TX_ATTENUATION
    {2, 2},  // 9: DB_TX_ATTENUATION
    {1, 1},  // 10: DBM_TX_POWER
    {1, 1},  // 11: ANTENNA
    {1, 1},  // 12: DB_ANTSIGNAL
    {1, 1},  // 13: DB_ANTNOISE
    {2, 2},  // 14: RX_FLAGS
    {2, 2},  // 15: TX_FLAGS
    {1, 1},  // 16: RTS_RETRIES
    {1, 1},  // 17: DATA_RETRIES
    {8, 4},  // 18: XCHANNEL (legacy)
    {3, 1},  // 19: MCS
    {8, 4},  // 20: AMPDU_STATUS
    {12, 2}, // 21: VHT
    {12, 8}, // 22: TIMESTAMP
    {12, 2}, // 23: HE
}};

constexpr std::array<double, 12> kBitsPerSubcarrier = {
    0.5,        // MCS 0: BPSK 1/2
    1.0,        // MCS 1: QPSK 1/2
    1.5,        // MCS 2: QPSK 3/4
    2.0,        // MCS 3: 16-QAM 1/2
    3.0,        // MCS 4: 16-QAM 3/4
    4.0,        // MCS 5: 64-QAM 2/3
    4.5,        // MCS 6: 64-QAM 3/4
    5.0,        // MCS 7: 64-QAM 5/6
    6.0,        // MCS 8: 256-QAM 3/4
    20.0 / 3.0, // MCS 9: 256-QAM 5/6
    7.5,        // MCS 10: 1024-QAM 3/4
    25.0 / 3.0, // MCS 11: 1024-QAM 5/6
};

} // namespace

double computeHtRateMbps(std::uint8_t mcs, bool is40MHz, bool shortGi) noexcept {
    if (mcs > 31U) {
        return 0.0;
    }
    const int nss = static_cast<int>(mcs / 8U) + 1;
    const std::size_t idx = static_cast<std::size_t>(mcs % 8U);
    const double nsd = is40MHz ? 108.0 : 52.0;
    const double symUs = shortGi ? 3.6 : 4.0;
    return (nsd * kBitsPerSubcarrier[idx] * static_cast<double>(nss)) / symUs;
}

double computeVhtRateMbps(std::uint8_t mcs, std::uint8_t nss, int bwMHz, bool shortGi) noexcept {
    if (mcs > 9U || nss == 0U || nss > 8U) {
        return 0.0;
    }
    double nsd = 52.0;
    switch (bwMHz) {
    case 20:
        nsd = 52.0;
        break;
    case 40:
        nsd = 108.0;
        break;
    case 80:
        nsd = 234.0;
        break;
    case 160:
        nsd = 468.0;
        break;
    default:
        return 0.0;
    }
    const double symUs = shortGi ? 3.6 : 4.0;
    return (nsd * kBitsPerSubcarrier[mcs] * static_cast<double>(nss)) / symUs;
}

double computeHeRateMbps(std::uint8_t mcs, std::uint8_t nss, int bwMHz,
                         std::uint8_t giCode) noexcept {
    if (mcs > 11U || nss == 0U || nss > 8U) {
        return 0.0;
    }
    double nsd = 234.0;
    switch (bwMHz) {
    case 20:
        nsd = 234.0;
        break;
    case 40:
        nsd = 468.0;
        break;
    case 80:
        nsd = 980.0;
        break;
    case 160:
        nsd = 1960.0;
        break;
    default:
        return 0.0;
    }
    double symUs = 13.6;
    switch (giCode) {
    case 0:
        symUs = 13.6; // 0.8 us GI
        break;
    case 1:
        symUs = 14.4; // 1.6 us GI
        break;
    case 2:
        symUs = 16.0; // 3.2 us GI
        break;
    default:
        symUs = 13.6;
        break;
    }
    return (nsd * kBitsPerSubcarrier[mcs] * static_cast<double>(nss)) / symUs;
}

RadiotapInfo parseRadiotap(std::span<const std::uint8_t> frame) noexcept {
    RadiotapInfo info;
    if (frame.size() < 8U) {
        return info;
    }
    // Radiotap version must be 0.
    if (frame[0] != 0U) {
        return info;
    }
    const std::uint16_t rtLen = readLe16(frame, 2U);
    if (rtLen < 8U || static_cast<std::size_t>(rtLen) > frame.size()) {
        return info;
    }

    info.valid = true;
    info.headerLength = rtLen;

    const std::uint32_t present0 = readLe32(frame, 4U);
    std::size_t offset = 8U;
    std::uint32_t curPresent = present0;
    int extWords = 0;
    while ((curPresent & 0x80000000U) != 0U) {
        if (offset + 4U > static_cast<std::size_t>(rtLen) || extWords >= 16) {
            return info;
        }
        curPresent = readLe32(frame, offset);
        offset += 4U;
        ++extWords;
    }

    // Parse standard fields in present word 0 (bits 0..23).
    for (std::size_t bit = 0; bit < kRadiotapFields.size(); ++bit) {
        if ((present0 & (1U << bit)) == 0U) {
            continue;
        }
        const FieldSpec spec = kRadiotapFields[bit];
        offset = alignUp(offset, spec.align);
        if (offset + spec.size > static_cast<std::size_t>(rtLen)) {
            break;
        }

        switch (bit) {
        case 1: { // FLAGS
            const std::uint8_t flags = frame[offset];
            info.hasFcs = (flags & 0x10U) != 0U;
            info.dataPad = (flags & 0x20U) != 0U;
            info.badFcs = (flags & 0x40U) != 0U;
            break;
        }
        case 2: { // RATE (500 kbps units)
            const std::uint8_t rateRaw = frame[offset];
            if (rateRaw > 0U && !info.dataRateMbps.has_value()) {
                info.dataRateMbps = static_cast<double>(rateRaw) * 0.5;
            }
            break;
        }
        case 3: { // CHANNEL
            const std::uint16_t freq = readLe16(frame, offset);
            if (freq > 0U) {
                info.frequencyMHz = static_cast<int>(freq);
            }
            break;
        }
        case 5: { // DBM_ANTSIGNAL
            if (!info.signalDbm.has_value()) {
                info.signalDbm = static_cast<double>(static_cast<std::int8_t>(frame[offset]));
            }
            break;
        }
        case 19: { // MCS (802.11n HT)
            const std::uint8_t known = frame[offset];
            const std::uint8_t flags = frame[offset + 1U];
            const std::uint8_t mcs = frame[offset + 2U];
            if ((known & 0x02U) != 0U && mcs <= 31U) {
                const bool is40 = ((known & 0x01U) != 0U) && ((flags & 0x03U) == 1U);
                const bool sgi = ((known & 0x04U) != 0U) && ((flags & 0x04U) != 0U);
                const double rate = computeHtRateMbps(mcs, is40, sgi);
                if (rate > 0.0) {
                    info.dataRateMbps = rate;
                }
            }
            break;
        }
        case 21: { // VHT (802.11ac)
            const std::uint16_t known = readLe16(frame, offset);
            const std::uint8_t flags = frame[offset + 2U];
            const std::uint8_t bwRaw = frame[offset + 3U];
            const bool sgi = ((known & 0x0004U) != 0U) && ((flags & 0x04U) != 0U);
            const int bwMHz = ((known & 0x0040U) != 0U) ? vhtBandwidthToMHz(bwRaw) : 20;
            for (std::size_t u = 0; u < 4U; ++u) {
                const std::uint8_t mcsNss = frame[offset + 4U + u];
                const std::uint8_t nss = mcsNss & 0x0FU;
                const std::uint8_t mcs = static_cast<std::uint8_t>((mcsNss >> 4U) & 0x0FU);
                if (nss > 0U && mcs <= 9U) {
                    const double rate = computeVhtRateMbps(mcs, nss, bwMHz, sgi);
                    if (rate > 0.0) {
                        info.dataRateMbps = rate;
                    }
                    break;
                }
            }
            break;
        }
        case 23: { // HE (802.11ax)
            const std::uint16_t data1 = readLe16(frame, offset);
            const std::uint16_t data2 = readLe16(frame, offset + 2U);
            const std::uint16_t data3 = readLe16(frame, offset + 4U);
            const std::uint16_t data5 = readLe16(frame, offset + 8U);
            const std::uint16_t data6 = readLe16(frame, offset + 10U);
            const bool mcsKnown = (data1 & 0x0020U) != 0U;
            if (mcsKnown) {
                const auto mcs = static_cast<std::uint8_t>((data3 & 0x0F00U) >> 8U);
                const bool bwKnown = (data1 & 0x4000U) != 0U;
                int bwMHz = 20;
                if (bwKnown) {
                    switch (data5 & 0x000FU) {
                    case 0:
                        bwMHz = 20;
                        break;
                    case 1:
                        bwMHz = 40;
                        break;
                    case 2:
                        bwMHz = 80;
                        break;
                    case 3:
                        bwMHz = 160;
                        break;
                    default:
                        bwMHz = 20;
                        break;
                    }
                }
                const bool giKnown = (data2 & 0x0002U) != 0U;
                const auto giCode =
                    giKnown ? static_cast<std::uint8_t>((data5 & 0x0030U) >> 4U) : std::uint8_t{0};
                std::uint8_t nss = static_cast<std::uint8_t>(data6 & 0x000FU);
                if (nss == 0U) {
                    nss = 1U;
                }
                const double rate = computeHeRateMbps(mcs, nss, bwMHz, giCode);
                if (rate > 0.0) {
                    info.dataRateMbps = rate;
                }
            }
            break;
        }
        default:
            break;
        }

        offset += spec.size;
    }

    return info;
}

} // namespace airmeter
