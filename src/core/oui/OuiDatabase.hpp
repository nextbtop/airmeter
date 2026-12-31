// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArrayView>
#include <QString>
#include <QStringView>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace airmeter {

class OuiDatabase {
  public:
    struct Entry {
        std::uint32_t prefix = 0;
        QString vendor;
    };

    OuiDatabase() = default;

    [[nodiscard]] static const OuiDatabase& instance();

    bool loadFromResource(const QString& resourcePath = QStringLiteral(":/airmeter/oui.tsv"));
    bool loadFromFile(const QString& filePath);
    bool loadFromBytes(QByteArrayView data);

    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] QString lookup(QStringView macAddress) const;

    [[nodiscard]] static std::optional<std::uint32_t>
    parseOuiPrefix(QStringView macAddress) noexcept;
    [[nodiscard]] static bool isLocallyAdministered(QStringView macAddress) noexcept;
    [[nodiscard]] static bool isUnicastMac(QStringView macAddress) noexcept;
    [[nodiscard]] static QString normalizeMac(QStringView macAddress);
    [[nodiscard]] static QString anonymizeMacPreservingOui(QStringView macAddress);

  private:
    std::vector<Entry> m_entries;
};

} // namespace airmeter
