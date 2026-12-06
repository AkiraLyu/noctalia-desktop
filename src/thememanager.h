/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_THEMEMANAGER_H
#define NOCTALIA_DESKTOP_THEMEMANAGER_H

#include <QByteArray>
#include <QColor>
#include <QObject>
#include <QString>
#include <QStringList>

class QFileSystemWatcher;
class QTimer;

namespace NoctaliaDesktop {

enum class LabelBackdropStyle {
    ScrimPill, // Adaptive contrast smoke/frosted pill (default: legible on any wallpaper)
    ThemePill, // Follows Noctalia surfaceColor/onSurfaceColor light/dark glass capsule
    Halo       // Borderless macOS floating text with 360-degree Gaussian-blurred halo
};

struct DesktopTheme {
    bool isDark = true;

    // Label colors over transparent wallpaper
    QColor labelColor = Qt::white;
    QColor labelShadowColor = QColor(0, 0, 0, 195);

    // Selected filename capsule (pill)
    QColor accentColor = QColor(0x50, 0x58, 0xb1);
    QColor onAccentColor = Qt::white;
    QColor inactivePillColor = QColor(0x56, 0x5a, 0x6c, 215);
    QColor onInactivePillColor = Qt::white;

    // Selected / hovered icon rounded backing plate
    QColor iconSelectFill = QColor(0, 0, 0, 72);
    QColor iconSelectBorder = QColor(255, 255, 255, 115);
    QColor iconHoverFill = QColor(255, 255, 255, 28);

    // Desktop rubberband selection marquee
    QColor rubberBandFill = QColor(0x50, 0x58, 0xb1, 56);
    QColor rubberBandBorder = QColor(0x50, 0x58, 0xb1, 220);

    // Inline editor & Quick Look preview surfaces
    QColor surfaceColor = QColor(0x1e, 0x1f, 0x2b, 240);
    QColor onSurfaceColor = Qt::white;
    QColor outlineColor = QColor(255, 255, 255, 64);

    QString source = QStringLiteral("default");

    bool operator==(const DesktopTheme& other) const = default;
};

struct ParsedPaletteTokens {
    QColor primary;
    QColor onPrimary;
    QColor surface;
    QColor onSurface;
    QColor outline;
    QColor shadow;
    bool valid = false;
    QString format;
};

// Pure helpers (independently unit-testable without GUI/IPC).
class ThemePaletteParser {
public:
    static double relativeLuminance(const QColor& color);
    static QColor contrastTextColor(const QColor& background);

    // Parses Noctalia flat/nested JSON palettes (matching noctalia/src/theme/json_output.cpp)
    // as well as camelCase (mPrimary) and pywal colors.json formats.
    static ParsedPaletteTokens parseJson(const QByteArray& jsonBytes, bool preferDark);

    // Parses the [theme] mode = "light"|"dark" entry from Noctalia's settings.toml.
    static QString parseNoctaliaThemeModeToml(const QString& tomlContent);

    // Derives coherent macOS-style desktop theme tokens from resolved colors and mode.
    static DesktopTheme buildTheme(
        bool isDark,
        const QColor& baseLabelColor,
        const QColor& baseShadowColor,
        const QColor& accent,
        const QColor& onAccent,
        const QColor& surface,
        const QColor& onSurface,
        const QColor& outline,
        const QString& source);

    static QString labelBackdropToString(LabelBackdropStyle style);
    static LabelBackdropStyle labelBackdropFromString(const QString& str);

    // Pure macOS Finder helper: returns length of the filename stem before the extension
    // (selects full name for directories and leading-dot dotfiles like ".bashrc").
    static int renameSelectionLength(const QString& fileName, bool isDir);
};

class Settings;

class ThemeManager : public QObject {
    Q_OBJECT
public:
    explicit ThemeManager(QObject* parent = nullptr);
    ~ThemeManager() override;

    void configure(const Settings& settings);
    void refresh();

    const DesktopTheme& theme() const { return theme_; }
    QString activePaletteFile() const { return activePaletteFile_; }

    static QString noctaliaStateSettingsPath();
    static QStringList candidatePalettePaths(const QString& configuredPath);

Q_SIGNALS:
    void themeChanged(const NoctaliaDesktop::DesktopTheme& theme);

private:
    void rebuildWatches();
    bool detectDarkMode() const;

    bool followNoctalia_;
    QString configuredPalettePath_;
    QColor customAccentColor_;
    QColor labelColor_;
    QColor shadowColor_;

    QString activePaletteFile_;
    DesktopTheme theme_;

    QFileSystemWatcher* watcher_;
    QTimer* debounceTimer_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_THEMEMANAGER_H
