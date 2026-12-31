// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/RouterFilterProxyModel.hpp"

#include "ui/RouterTableModel.hpp"

namespace airmeter {

RouterFilterProxyModel::RouterFilterProxyModel(QObject* parent) : QSortFilterProxyModel(parent) {
    setSortRole(SortValueRole);
    setDynamicSortFilter(true);
}

void RouterFilterProxyModel::setSearchText(const QString& text) {
    const QString cleaned = text.trimmed();
    if (m_searchText == cleaned) {
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
    m_searchText = cleaned;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_searchText = cleaned;
    invalidateFilter();
#endif
}

void RouterFilterProxyModel::setBandFilter(WifiBand band) {
    if (m_bandFilter == band) {
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
    m_bandFilter = band;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_bandFilter = band;
    invalidateFilter();
#endif
}

bool RouterFilterProxyModel::filterAcceptsRow(int sourceRow,
                                              const QModelIndex& sourceParent) const {
    const auto* model = sourceModel();
    if (model == nullptr) {
        return true;
    }

    if (m_bandFilter != WifiBand::Unknown) {
        const QModelIndex bandIdx = model->index(sourceRow, 0, sourceParent);
        const auto rowBand = static_cast<WifiBand>(bandIdx.data(BandRole).toInt());
        if (rowBand != m_bandFilter) {
            return false;
        }
    }

    if (m_searchText.isEmpty()) {
        return true;
    }

    const int cols = model->columnCount(sourceParent);
    for (int col = 0; col < cols; ++col) {
        const QString text = model->index(sourceRow, col, sourceParent).data(Qt::DisplayRole).toString();
        if (text.contains(m_searchText, Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

bool RouterFilterProxyModel::lessThan(const QModelIndex& sourceLeft,
                                      const QModelIndex& sourceRight) const {
    const QVariant l = sourceLeft.data(SortValueRole);
    const QVariant r = sourceRight.data(SortValueRole);
    if (l.metaType().id() == QMetaType::Double || r.metaType().id() == QMetaType::Double) {
        return l.toDouble() < r.toDouble();
    }
    if (l.metaType().id() == QMetaType::Int && r.metaType().id() == QMetaType::Int) {
        return l.toInt() < r.toInt();
    }
    return QString::localeAwareCompare(l.toString(), r.toString()) < 0;
}

} // namespace airmeter
