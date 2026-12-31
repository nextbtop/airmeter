// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <unordered_map>
#include <unordered_set>

namespace airmeter {

// Per-QoS-TID 12-bit (modulo-4096) 802.11 sequence-number deduplicator & gap estimator.
// - Deduplicates retransmissions without dropping frames whose first attempt was missed.
// - Handles out-of-order arrivals (e.g., A-MPDU BlockAck retries) within a 256-seq window.
// - Estimates missed frames from forward gaps <= 512; tracks >512 wrap/idle jumps separately.
class SeqTracker {
  public:
    bool observe(std::uint8_t tid, std::int32_t seq);

    [[nodiscard]] std::uint64_t uniqueFrames() const noexcept {
        return m_unique;
    }
    [[nodiscard]] std::uint64_t duplicateFrames() const noexcept {
        return m_dups;
    }
    [[nodiscard]] std::uint64_t missedFrames() const noexcept {
        return m_missed;
    }
    [[nodiscard]] std::uint64_t largeJumps() const noexcept {
        return m_largeJumps;
    }
    [[nodiscard]] double lossPct() const noexcept {
        const std::uint64_t denom = m_unique + m_missed;
        return denom > 0U ? (100.0 * static_cast<double>(m_missed) / static_cast<double>(denom))
                          : 0.0;
    }

  private:
    struct TidState {
        std::uint16_t high = 0;
        std::unordered_set<std::uint16_t> window;
    };

    std::unordered_map<std::uint8_t, TidState> m_tids;
    std::uint64_t m_unique = 0;
    std::uint64_t m_dups = 0;
    std::uint64_t m_missed = 0;
    std::uint64_t m_largeJumps = 0;
};

} // namespace airmeter
