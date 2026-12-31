// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringView>
#include <cstdint>
#include <optional>

namespace airmeter {

enum class WifiBand : std::uint8_t {
    Unknown = 0,
    Band24GHz,
    Band5GHz,
    Band6GHz,
};

enum class ChannelWidth : std::uint16_t {
    Unknown = 0,
    Width20MHz = 20,
    Width40MHz = 40,
    Width80MHz = 80,
    Width160MHz = 160,
    Width80Plus80MHz = 161,
    Width320MHz = 320,
};

enum class WifiStandard : std::uint8_t {
    Unknown = 0,
    Wifi1_80211b,
    Wifi2_80211a,
    Wifi3_80211g,
    Wifi4_80211n,
    Wifi5_80211ac,
    Wifi6_80211ax,
    Wifi6E_80211ax,
    Wifi7_80211be,
};

struct FrequencyRange {
    int lowMHz = 0;
    int highMHz = 0;
    int centerMHz = 0;

    [[nodiscard]] bool isValid() const noexcept {
        return lowMHz > 0 && highMHz > lowMHz;
    }
};

struct MonitorChannelConfig {
    int primaryFreqMHz = 0;
    int channel = 0;
    WifiBand band = WifiBand::Unknown;
    ChannelWidth width = ChannelWidth::Width20MHz;
    int centerFreq1MHz = 0;
    int centerFreq2MHz = 0;
    QString widthCode;    // Normalized: "HT20", "HT40+", "HT40-", "80", "160", "320"
    QString displayWidth; // Human-friendly: "20 MHz", "40 MHz (+)", "80 MHz", ...
    bool valid = false;
    QString errorMessage;
};

[[nodiscard]] WifiBand bandFromFrequency(int freqMHz) noexcept;
[[nodiscard]] int frequencyToChannel(int freqMHz) noexcept;
[[nodiscard]] int channelToFrequency(WifiBand band, int channel) noexcept;
[[nodiscard]] int channelToFrequencyAuto(int channel, WifiBand bandHint = WifiBand::Unknown) noexcept;
[[nodiscard]] bool isDfsChannel(WifiBand band, int channel) noexcept;
[[nodiscard]] bool is6GHzPscChannel(int channel) noexcept;
[[nodiscard]] int channelWidthMHz(ChannelWidth width) noexcept;

[[nodiscard]] QString resolveHt40Direction(WifiBand band, int channel,
                                           QStringView requested = u"HT40");
[[nodiscard]] MonitorChannelConfig
computeMonitorConfig(int channel, QStringView widthCode, WifiBand bandHint = WifiBand::Unknown,
                     int explicitFreqMHz = 0, int explicitCenter1MHz = 0);

[[nodiscard]] FrequencyRange computePrimarySpan(int primaryFreqMHz, int centerFreq1MHz,
                                                ChannelWidth width) noexcept;
[[nodiscard]] std::optional<FrequencyRange> computeSecondarySpan(int centerFreq2MHz,
                                                                 ChannelWidth width) noexcept;
[[nodiscard]] bool rangesOverlap(const FrequencyRange& a, const FrequencyRange& b) noexcept;

[[nodiscard]] QString bandToString(WifiBand band);
[[nodiscard]] QString channelWidthToString(ChannelWidth width);
[[nodiscard]] QString monitorWidthDisplay(QStringView widthCode);
[[nodiscard]] QString wifiStandardToString(WifiStandard standard);
[[nodiscard]] QString wifiStandardDetailedString(WifiStandard standard);

[[nodiscard]] WifiBand bandFromString(QStringView text) noexcept;
[[nodiscard]] ChannelWidth channelWidthFromMHz(int widthMHz) noexcept;
[[nodiscard]] WifiStandard wifiStandardFromString(QStringView text) noexcept;

} // namespace airmeter
