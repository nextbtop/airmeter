// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/models/ChannelMath.hpp"

#include <QSortFilterProxyModel>
#include <QString>

namespace airmeter {

class RouterFilterProxyModel : public QSortFilterProxyModel {
    Q_OBJECT

  public:
    explicit RouterFilterProxyModel(QObject* parent = nullptr);

    void setSearchText(const QString& text);
    void setBandFilter(WifiBand band); // WifiBand::Unknown = All bands

    [[nodiscard]] QString searchText() const {
        return m_searchText;
    }
    [[nodiscard]] WifiBand bandFilter() const noexcept {
        return m_bandFilter;
    }

  protected:
    [[nodiscard]] bool filterAcceptsRow(int sourceRow,
                                        const QModelIndex& sourceParent) const override;
    [[nodiscard]] bool lessThan(const QModelIndex& sourceLeft,
                                const QModelIndex& sourceRight) const override;

  private:
    QString m_searchText;
    WifiBand m_bandFilter = WifiBand::Unknown;
};

} // namespace airmeter
