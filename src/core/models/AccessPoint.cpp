// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/models/AccessPoint.hpp"

namespace airmeter {

QString SecurityInfo::summary() const {
    if (hasOwe && !hasWpa2 && !hasWpa3) {
        return hasOweTransition ? QStringLiteral("OWE Transition") : QStringLiteral("OWE");
    }
    if (hasWpa3 && hasWpa2) {
        return hasEnterprise ? QStringLiteral("WPA2/WPA3-Enterprise") : QStringLiteral("WPA2/WPA3");
    }
    if (hasWpa3) {
        return hasEnterprise ? QStringLiteral("WPA3-Enterprise") : QStringLiteral("WPA3-SAE");
    }
    if (hasWpa2 && hasWpa1) {
        return hasEnterprise ? QStringLiteral("WPA/WPA2-Enterprise")
                             : QStringLiteral("WPA/WPA2-PSK");
    }
    if (hasWpa2) {
        return hasEnterprise ? QStringLiteral("WPA2-Enterprise") : QStringLiteral("WPA2-PSK");
    }
    if (hasWpa1) {
        return hasEnterprise ? QStringLiteral("WPA-Enterprise") : QStringLiteral("WPA-PSK");
    }
    if (hasOweTransition) {
        return QStringLiteral("OWE Transition");
    }
    if (privacyBit) {
        return QStringLiteral("WEP");
    }
    return QStringLiteral("Open");
}

FrequencyRange AccessPoint::primaryFrequencyRange() const noexcept {
    return computePrimarySpan(frequencyMHz, centerFreq1MHz, channelWidth);
}

QString AccessPoint::displaySsid() const {
    if (isHidden || ssid.isEmpty()) {
        return QStringLiteral("<Hidden>");
    }
    return ssid;
}

QString AccessPoint::formattedChannel() const {
    const QString base = QString::number(channel);
    const QString widthText = monitorWidthDisplay(monitorWidthCode());
    if (channelWidth == ChannelWidth::Unknown) {
        return isDfs ? QStringLiteral("%1 (DFS)").arg(base) : base;
    }
    if (isDfs) {
        return QStringLiteral("%1 (%2, DFS)").arg(base, widthText);
    }
    return QStringLiteral("%1 (%2)").arg(base, widthText);
}

QString AccessPoint::monitorWidthCode() const {
    switch (channelWidth) {
    case ChannelWidth::Width20MHz:
    case ChannelWidth::Unknown:
        return QStringLiteral("HT20");
    case ChannelWidth::Width40MHz:
        if (htSecondaryOffset > 0 || (centerFreq1MHz > 0 && centerFreq1MHz > frequencyMHz)) {
            return QStringLiteral("HT40+");
        }
        if (htSecondaryOffset < 0 || (centerFreq1MHz > 0 && centerFreq1MHz < frequencyMHz)) {
            return QStringLiteral("HT40-");
        }
        return resolveHt40Direction(band, channel, u"HT40");
    case ChannelWidth::Width80MHz:
    case ChannelWidth::Width80Plus80MHz:
        return QStringLiteral("80");
    case ChannelWidth::Width160MHz:
        return QStringLiteral("160");
    case ChannelWidth::Width320MHz:
        return QStringLiteral("320");
    }
    return QStringLiteral("HT20");
}

} // namespace airmeter
