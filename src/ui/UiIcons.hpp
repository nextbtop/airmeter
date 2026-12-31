// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

namespace airmeter {

[[nodiscard]] QIcon makeTintedSvgIcon(const QString& resourcePath, const QColor& color,
                                      int sizePx = 18);
[[nodiscard]] QIcon makeAppIcon();

} // namespace airmeter
