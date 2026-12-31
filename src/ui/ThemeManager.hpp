// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QPalette>
#include <QString>
#include <QStringView>
#include <cstdint>

namespace airmeter {

enum class AppTheme : std::uint8_t {
    System = 0,
    Light,
    Dark,
};

void captureInitialSystemTheme();
void applyTheme(AppTheme theme);

[[nodiscard]] AppTheme currentTheme() noexcept;
[[nodiscard]] QString themeToString(AppTheme theme);
[[nodiscard]] AppTheme themeFromString(QStringView text) noexcept;
[[nodiscard]] bool isDarkPalette(const QPalette& palette) noexcept;
[[nodiscard]] bool isAppDarkTheme() noexcept;

} // namespace airmeter
