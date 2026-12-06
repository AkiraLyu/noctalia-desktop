/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "screenassignments.h"

#include "settings.h"
#include "volumesource.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTimer>

namespace NoctaliaDesktop {

namespace {
constexpr int kSaveDebounceMs = 500;
} // namespace

ScreenAssignmentStore::ScreenAssignmentStore(QObject* parent)
    : QObject(parent),
      filePath_(),
      assignments_(),
      dirty_(false),
      saveTimer_(new QTimer(this)) {
    saveTimer_->setSingleShot(true);
    saveTimer_->setInterval(kSaveDebounceMs);
    connect(saveTimer_, &QTimer::timeout, this, &ScreenAssignmentStore::save);
}

ScreenAssignmentStore::~ScreenAssignmentStore() {
    if(saveTimer_) {
        saveTimer_->stop();
    }
    if(dirty_) {
        save();
    }
}

void ScreenAssignmentStore::load(const QString& profileName) {
    if(saveTimer_) {
        saveTimer_->stop();
    }
    assignments_.clear();
    dirty_ = false;
    filePath_ = Settings::profileDir(profileName, false) + QStringLiteral("/screen-assignments.conf");
    if(!QFile::exists(filePath_)) {
        return;
    }

    QSettings s(filePath_, QSettings::IniFormat);
    s.beginGroup(QStringLiteral("Assignments"));
    const QStringList keys = s.childKeys();
    for(const QString& fileName : keys) {
        const QString screen = s.value(fileName).toString().trimmed();
        if(!fileName.isEmpty() && !screen.isEmpty()) {
            assignments_.insert(fileName, screen);
        }
    }
    s.endGroup();
}

void ScreenAssignmentStore::save() {
    if(filePath_.isEmpty()) {
        return;
    }
    if(saveTimer_) {
        saveTimer_->stop();
    }
    QDir().mkpath(QFileInfo(filePath_).absolutePath());
    QSettings s(filePath_, QSettings::IniFormat);
    s.clear();
    s.beginGroup(QStringLiteral("Assignments"));
    for(auto it = assignments_.constBegin(); it != assignments_.constEnd(); ++it) {
        if(!it.key().isEmpty() && !it.value().isEmpty()) {
            s.setValue(it.key(), it.value());
        }
    }
    s.endGroup();
    s.sync();
    dirty_ = false;
}

void ScreenAssignmentStore::scheduleSave() {
    dirty_ = true;
    if(saveTimer_) {
        saveTimer_->start();
    }
}

QString ScreenAssignmentStore::assignedScreen(const QString& fileName) const {
    return assignments_.value(fileName);
}

void ScreenAssignmentStore::assignFile(const QString& fileName, const QString& screenName) {
    assignFiles({fileName}, screenName);
}

void ScreenAssignmentStore::assignFiles(const QStringList& fileNames, const QString& screenName) {
    const QString cleanedScreen = screenName.trimmed();
    bool changed = false;
    for(const QString& name : fileNames) {
        if(name.isEmpty()) {
            continue;
        }
        if(cleanedScreen.isEmpty()) {
            if(assignments_.remove(name) > 0) {
                changed = true;
            }
        }
        else if(assignments_.value(name) != cleanedScreen) {
            assignments_.insert(name, cleanedScreen);
            changed = true;
        }
    }
    if(changed) {
        scheduleSave();
        Q_EMIT assignmentsChanged();
    }
}

void ScreenAssignmentStore::renameFile(const QString& oldName, const QString& newName) {
    if(oldName.isEmpty() || newName.isEmpty() || oldName == newName) {
        return;
    }
    const auto it = assignments_.constFind(oldName);
    if(it != assignments_.constEnd()) {
        const QString screen = it.value();
        assignments_.remove(oldName);
        assignments_.insert(newName, screen);
        scheduleSave();
    }
}

void ScreenAssignmentStore::pruneMissing(const QString& desktopDir) {
    if(desktopDir.isEmpty() || assignments_.isEmpty()) {
        return;
    }
    const QString prefix = QDir::cleanPath(desktopDir) + QLatin1Char('/');
    bool changed = false;
    for(auto it = assignments_.begin(); it != assignments_.end();) {
        // Keep volume shortcut screen assignments across unmount/remount and clean exit.
        if(VolumeClassifier::isVolumeShortcutFileName(it.key())) {
            ++it;
            continue;
        }
        const QFileInfo fi(prefix + it.key());
        if(!fi.exists() && !fi.isSymLink()) {
            it = assignments_.erase(it);
            changed = true;
        }
        else {
            ++it;
        }
    }
    if(changed) {
        scheduleSave();
    }
}

bool ScreenAssignmentStore::isVisibleOnScreen(
    const QString& fileName,
    const QString& screenName,
    const QString& primaryScreenName,
    const QStringList& connectedScreens,
    MultiScreenPolicy policy) const {
    return ScreenAssignmentResolver::isFileVisibleOnScreen(
        fileName, screenName, primaryScreenName, connectedScreens, policy, assignments_);
}

} // namespace NoctaliaDesktop
