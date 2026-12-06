/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "widgettracker.h"

#include "settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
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

QString readTextFile(const QString& path) {
    QFile file(path);
    if(file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString::fromUtf8(file.readAll());
    }
    return QString();
}

} // namespace

WidgetTracker::WidgetTracker(QObject* parent)
    : QObject(parent),
      enabled_(true),
      mergedDoc_(),
      manualRects_(),
      watcher_(new QFileSystemWatcher(this)),
      debounceTimer_(new QTimer(this)) {

    debounceTimer_->setSingleShot(true);
    debounceTimer_->setInterval(150);
    connect(debounceTimer_, &QTimer::timeout, this, &WidgetTracker::refresh);

    auto schedule = [this] {
        debounceTimer_->start();
    };
    connect(watcher_, &QFileSystemWatcher::fileChanged, this, schedule);
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, schedule);
}

WidgetTracker::~WidgetTracker() = default;

QString WidgetTracker::noctaliaUserConfigPath() {
    return Settings::xdgUserConfigDir() + QStringLiteral("/noctalia/config.toml");
}

QString WidgetTracker::noctaliaStateSettingsPath() {
    return xdgStateHome() + QStringLiteral("/noctalia/settings.toml");
}

void WidgetTracker::setEnabled(bool enabled) {
    enabled_ = enabled;
    rebuildWatches();
    refresh();
}

void WidgetTracker::rebuildWatches() {
    const QStringList files = watcher_->files();
    if(!files.isEmpty()) {
        watcher_->removePaths(files);
    }
    const QStringList dirs = watcher_->directories();
    if(!dirs.isEmpty()) {
        watcher_->removePaths(dirs);
    }
    if(!enabled_) {
        return;
    }

    auto watchFileAndDir = [this](const QString& path) {
        const QFileInfo fi(path);
        if(fi.exists() && fi.isFile()) {
            watcher_->addPath(fi.absoluteFilePath());
        }
        const QString dir = fi.absolutePath();
        if(QDir(dir).exists()) {
            watcher_->addPath(dir);
        }
    };

    watchFileAndDir(noctaliaUserConfigPath());
    watchFileAndDir(noctaliaStateSettingsPath());
}

void WidgetTracker::refresh() {
    if(!enabled_) {
        mergedDoc_ = NoctaliaWidgetsDocument{};
        Q_EMIT widgetsChanged();
        return;
    }

    const QString cfgPath = noctaliaUserConfigPath();
    const QString statePath = noctaliaStateSettingsPath();

    // Re-attach file watches after atomic rename writes by Noctalia.
    if(QFile::exists(cfgPath) && !watcher_->files().contains(cfgPath)) {
        watcher_->addPath(cfgPath);
    }
    if(QFile::exists(statePath) && !watcher_->files().contains(statePath)) {
        watcher_->addPath(statePath);
    }

    const NoctaliaWidgetsDocument baseDoc = WidgetLayoutParser::parseToml(readTextFile(cfgPath));
    const NoctaliaWidgetsDocument stateDoc = WidgetLayoutParser::parseToml(readTextFile(statePath));
    mergedDoc_ = WidgetLayoutParser::mergeDocuments(baseDoc, stateDoc);
    Q_EMIT widgetsChanged();
}

void WidgetTracker::setManualExclusionRects(const QString& screenName, const QVector<QRect>& rects) {
    const QString key = screenName.trimmed();
    if(rects.isEmpty()) {
        if(manualRects_.remove(key) > 0) {
            Q_EMIT widgetsChanged();
        }
        return;
    }
    if(manualRects_.value(key) != rects) {
        manualRects_.insert(key, rects);
        Q_EMIT widgetsChanged();
    }
}

QVector<QRect> WidgetTracker::manualExclusionRects(const QString& screenName) const {
    QVector<QRect> result = manualRects_.value(QString()); // wildcard screen rects
    if(!screenName.isEmpty()) {
        result.append(manualRects_.value(screenName));
    }
    return result;
}

QVector<QRect> WidgetTracker::inputHoleRects(
    const QString& outputName,
    bool isPrimaryOutput,
    const QSize& outputLogicalSize,
    const QPoint& surfaceOriginInOutput,
    const QSize& surfaceLogicalSize) const {
    const QSize clipSize = surfaceLogicalSize.isEmpty() ? outputLogicalSize : surfaceLogicalSize;
    QVector<QRect> rects;
    if(enabled_) {
        const QVector<QRect> outputRects = WidgetLayoutParser::computeOutputRects(
            mergedDoc_, outputName, isPrimaryOutput, outputLogicalSize, 0);
        rects = WidgetLayoutParser::mapOutputRectsToSurface(outputRects, surfaceOriginInOutput, clipSize);
    }
    const QRect bounds(0, 0, clipSize.width(), clipSize.height());
    const QVector<QRect> manual = manualExclusionRects(outputName);
    for(const QRect& r : manual) {
        const QRect clipped = bounds.isEmpty() ? r : r.intersected(bounds);
        if(!clipped.isEmpty()) {
            rects.push_back(clipped);
        }
    }
    return rects;
}

QVector<QRect> WidgetTracker::layoutExclusionRects(
    const QString& outputName,
    bool isPrimaryOutput,
    const QSize& outputLogicalSize,
    int paddingPx,
    const QPoint& surfaceOriginInOutput,
    const QSize& surfaceLogicalSize) const {
    const QSize clipSize = surfaceLogicalSize.isEmpty() ? outputLogicalSize : surfaceLogicalSize;
    QVector<QRect> rects;
    if(enabled_) {
        const QVector<QRect> outputRects = WidgetLayoutParser::computeOutputRects(
            mergedDoc_, outputName, isPrimaryOutput, outputLogicalSize, paddingPx);
        rects = WidgetLayoutParser::mapOutputRectsToSurface(outputRects, surfaceOriginInOutput, clipSize);
    }
    const int pad = std::max(0, paddingPx);
    const QRect bounds(0, 0, clipSize.width(), clipSize.height());
    const QVector<QRect> manual = manualExclusionRects(outputName);
    for(const QRect& r : manual) {
        const QRect expanded = r.adjusted(-pad, -pad, pad, pad);
        const QRect clipped = bounds.isEmpty() ? expanded : expanded.intersected(bounds);
        if(!clipped.isEmpty()) {
            rects.push_back(clipped);
        }
    }
    return rects;
}

} // namespace NoctaliaDesktop
