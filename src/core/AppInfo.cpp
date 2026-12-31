// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/AppInfo.hpp"

#include "airmeter/Version.hpp"

#include <QtGlobal>

namespace airmeter {

QString appDisplayTitle() {
    return QString::fromLatin1(kAppName);
}

QString appVersionString() {
    return QString::fromLatin1(kAppVersion);
}

QString buildSummary() {
    return QStringLiteral("%1 %2 (Qt %3)")
        .arg(appDisplayTitle(), appVersionString(), QString::fromLatin1(qVersion()));
}

} // namespace airmeter
