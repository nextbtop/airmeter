// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace airmeter {

struct RadiotapInfo {
    bool valid = false;
    std::uint16_t headerLength = 0;
    bool hasFcs = false;
    bool badFcs = false;
    bool dataPad = false;
    std::optional<int> frequencyMHz;
    std::optional<double> signalDbm;
    std::optional<double> dataRateMbps;
};

[[nodiscard]] RadiotapInfo parseRadiotap(std::span<const std::uint8_t> frame) noexcept;

// Exposed for deterministic unit testing of PHY rate tables.
[[nodiscard]] double computeHtRateMbps(std::uint8_t mcs, bool is40MHz, bool shortGi) noexcept;
[[nodiscard]] double computeVhtRateMbps(std::uint8_t mcs, std::uint8_t nss, int bwMHz,
                                        bool shortGi) noexcept;
[[nodiscard]] double computeHeRateMbps(std::uint8_t mcs, std::uint8_t nss, int bwMHz,
                                       std::uint8_t giCode) noexcept;

} // namespace airmeter
