// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/analyzer/SeqTracker.hpp"

namespace airmeter {

bool SeqTracker::observe(std::uint8_t tid, std::int32_t seqRaw) {
    if (seqRaw < 0 || seqRaw > 4095) {
        ++m_unique;
        return true;
    }
    const auto seq = static_cast<std::uint16_t>(seqRaw);

    auto it = m_tids.find(tid);
    if (it == m_tids.end()) {
        TidState state;
        state.high = seq;
        state.window.insert(seq);
        m_tids.emplace(tid, std::move(state));
        ++m_unique;
        return true;
    }

    TidState& state = it->second;
    if (state.window.contains(seq)) {
        ++m_dups;
        return false;
    }

    const auto fwd = static_cast<std::uint16_t>((seq + 4096U - state.high) & 0x0FFFU);
    if (fwd == 0U) {
        ++m_dups;
        return false;
    }

    if (fwd < 2048U) {
        if (fwd <= 512U) {
            for (std::uint16_t k = 1U; k < fwd; ++k) {
                const auto missingSeq = static_cast<std::uint16_t>((state.high + k) & 0x0FFFU);
                if (!state.window.contains(missingSeq)) {
                    ++m_missed;
                }
            }
        } else {
            ++m_largeJumps;
        }

        state.high = seq;
        state.window.insert(seq);
        if (state.window.size() > 256U) {
            std::unordered_set<std::uint16_t> pruned;
            pruned.reserve(256U);
            for (std::uint16_t s : state.window) {
                const auto age = static_cast<std::uint16_t>((seq + 4096U - s) & 0x0FFFU);
                if (age < 256U) {
                    pruned.insert(s);
                }
            }
            state.window = std::move(pruned);
        }
        ++m_unique;
        return true;
    }

    // Slightly older out-of-order frame arriving late (e.g., BlockAck retry).
    const auto back = static_cast<std::uint16_t>((state.high + 4096U - seq) & 0x0FFFU);
    if (back <= 256U) {
        state.window.insert(seq);
        if (m_missed > 0U) {
            --m_missed;
        }
        ++m_unique;
        return true;
    }

    ++m_dups;
    return false;
}

} // namespace airmeter
