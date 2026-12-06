/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "thememanager.h"

#include "settings.h"
#include "shellbridge.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QPalette>
#include <QStandardPaths>
#include <QStyleHints>
#include <QTimer>

namespace NoctaliaDesktop {

namespace {

QString xdgStateHome() {
    const QByteArray env = qgetenv("XDG_STATE_HOME");
    if(!env.isEmpty()) {
        return QDir::cleanPath(QString::fromLocal8Bit(env));
    }
    return QDir::homePath() + QStringLiteral("/.local/state");
}

QString xdgCacheHome() {
    const QString cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    if(!cache.isEmpty()) {
        return QDir::cleanPath(cache);
    }
    return QDir::homePath() + QStringLiteral("/.cache");
}

} // namespace

ThemeManager::ThemeManager(QObject* parent)
    : QObject(parent),
      followNoctalia_(true),
      configuredPalettePath_(),
      customAccentColor_(),
      labelColor_(Qt::white),
      shadowColor_(QColor(0, 0, 0, 195)),
      activePaletteFile_(),
      theme_(),
      watcher_(new QFileSystemWatcher(this)),
      debounceTimer_(new QTimer(this)) {

    debounceTimer_->setSingleShot(true);
    debounceTimer_->setInterval(150);
    connect(debounceTimer_, &QTimer::timeout, this, &ThemeManager::refresh);

    auto scheduleRefresh = [this] {
        debounceTimer_->start();
    };
    connect(watcher_, &QFileSystemWatcher::fileChanged, this, scheduleRefresh);
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, scheduleRefresh);
}

ThemeManager::~ThemeManager() = default;

QString ThemeManager::noctaliaStateSettingsPath() {
    return xdgStateHome() + QStringLiteral("/noctalia/settings.toml");
}

QStringList ThemeManager::candidatePalettePaths(const QString& configuredPath) {
    QStringList paths;
    const QString trimmed = configuredPath.trimmed();
    if(!trimmed.isEmpty()) {
        QString expanded = trimmed;
        if(expanded.startsWith(QLatin1String("~/"))) {
            expanded = QDir::homePath() + expanded.mid(1);
        }
        paths << QDir::cleanPath(expanded);
    }
    const QString cfgRoot = Settings::xdgUserConfigDir();
    const QString cacheRoot = xdgCacheHome();
    paths << (cfgRoot + QStringLiteral("/noctalia-desktop/colors.json"))
          << (cfgRoot + QStringLiteral("/noctalia/colors.json"))
          << (cacheRoot + QStringLiteral("/noctalia/colors.json"))
          << (cacheRoot + QStringLiteral("/wal/colors.json"));
    paths.removeDuplicates();
    return paths;
}

void ThemeManager::configure(const Settings& settings) {
    followNoctalia_ = settings.followNoctaliaTheme();
    configuredPalettePath_ = settings.themePalettePath();
    customAccentColor_ = settings.desktopAccentColor();
    labelColor_ = settings.desktopFgColor();
    shadowColor_ = settings.desktopShadowColor();

    rebuildWatches();
    refresh();
}

void ThemeManager::rebuildWatches() {
    const QStringList existingFiles = watcher_->files();
    if(!existingFiles.isEmpty()) {
        watcher_->removePaths(existingFiles);
    }
    const QStringList existingDirs = watcher_->directories();
    if(!existingDirs.isEmpty()) {
        watcher_->removePaths(existingDirs);
    }

    if(!followNoctalia_) {
        return;
    }

    auto watchPathAndParent = [this](const QString& filePath) {
        if(filePath.isEmpty()) {
            return;
        }
        const QFileInfo fi(filePath);
        if(fi.exists() && fi.isFile()) {
            watcher_->addPath(fi.absoluteFilePath());
        }
        const QString parentDir = fi.absolutePath();
        if(QDir(parentDir).exists()) {
            watcher_->addPath(parentDir);
        }
    };

    watchPathAndParent(noctaliaStateSettingsPath());
    for(const QString& candidate : candidatePalettePaths(configuredPalettePath_)) {
        watchPathAndParent(candidate);
    }
}

bool ThemeManager::detectDarkMode() const {
    if(followNoctalia_) {
        const QString ipcMode = NoctaliaBridge::queryThemeMode();
        if(ipcMode == QLatin1String("dark")) {
            return true;
        }
        if(ipcMode == QLatin1String("light")) {
            return false;
        }

        QFile stateFile(noctaliaStateSettingsPath());
        if(stateFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString tomlMode = ThemePaletteParser::parseNoctaliaThemeModeToml(
                QString::fromUtf8(stateFile.readAll()));
            if(tomlMode == QLatin1String("dark")) {
                return true;
            }
            if(tomlMode == QLatin1String("light")) {
                return false;
            }
        }
    }

    if(const auto* hints = QGuiApplication::styleHints()) {
        const Qt::ColorScheme scheme = hints->colorScheme();
        if(scheme == Qt::ColorScheme::Dark) {
            return true;
        }
        if(scheme == Qt::ColorScheme::Light) {
            return false;
        }
    }
    return ThemePaletteParser::relativeLuminance(QApplication::palette().color(QPalette::Window)) < 0.35;
}

void ThemeManager::refresh() {
    const bool isDark = detectDarkMode();
    activePaletteFile_.clear();

    QColor accent;
    QColor onAccent;
    QColor surface;
    QColor onSurface;
    QColor outline;
    QString source = QStringLiteral("qt-palette");

    if(followNoctalia_) {
        const QStringList candidates = candidatePalettePaths(configuredPalettePath_);
        for(const QString& candidate : candidates) {
            QFile f(candidate);
            if(!f.exists() || !f.open(QIODevice::ReadOnly)) {
                continue;
            }
            const ParsedPaletteTokens parsed = ThemePaletteParser::parseJson(f.readAll(), isDark);
            if(parsed.valid) {
                accent = parsed.primary;
                onAccent = parsed.onPrimary;
                surface = parsed.surface;
                onSurface = parsed.onSurface;
                outline = parsed.outline;
                activePaletteFile_ = candidate;
                source = parsed.format;
                if(!watcher_->files().contains(candidate)) {
                    watcher_->addPath(candidate);
                }
                break;
            }
        }

        const QString statePath = noctaliaStateSettingsPath();
        if(QFile::exists(statePath) && !watcher_->files().contains(statePath)) {
            watcher_->addPath(statePath);
        }
    }

    if(!accent.isValid() && customAccentColor_.isValid()) {
        accent = customAccentColor_;
        source = QStringLiteral("custom");
    }

    if(!accent.isValid()) {
        const QPalette sysPal = QApplication::palette();
        accent = sysPal.color(QPalette::Active, QPalette::Highlight);
        onAccent = sysPal.color(QPalette::Active, QPalette::HighlightedText);
        if(!surface.isValid()) {
            surface = sysPal.color(QPalette::Active, QPalette::Window);
            onSurface = sysPal.color(QPalette::Active, QPalette::WindowText);
        }
    }

    const DesktopTheme next = ThemePaletteParser::buildTheme(
        isDark,
        labelColor_,
        shadowColor_,
        accent,
        onAccent,
        surface,
        onSurface,
        outline,
        source);

    if(next != theme_) {
        theme_ = next;
        Q_EMIT themeChanged(theme_);
    }
}

} // namespace NoctaliaDesktop
