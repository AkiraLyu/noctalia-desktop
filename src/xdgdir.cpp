/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "xdgdir.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

namespace NoctaliaDesktop {

namespace {
const QRegularExpression& desktopDirRegex() {
    static const QRegularExpression re(QStringLiteral("XDG_DESKTOP_DIR=\"([^\\n\"]*)\""));
    return re;
}
} // namespace

QString XdgDir::userDirsFilePath() {
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QStringLiteral("/user-dirs.dirs");
}

QString XdgDir::readUserDirsFile() {
    QFile file(userDirsFilePath());
    if(file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString::fromLocal8Bit(file.readAll());
    }
    return QString();
}

QString XdgDir::readDesktopDir() {
    const QString content = readUserDirsFile();
    if(!content.isEmpty()) {
        QRegularExpressionMatch match;
        if(content.lastIndexOf(desktopDirRegex(), -1, &match) != -1) {
            QString dir = match.captured(1).trimmed();
            if(dir.startsWith(QStringLiteral("$HOME"))) {
                dir = QStandardPaths::writableLocation(QStandardPaths::HomeLocation) + dir.mid(5);
            }
            if(!dir.isEmpty()) {
                return QDir::cleanPath(dir);
            }
        }
    }
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation) + QStringLiteral("/Desktop"));
}

bool XdgDir::setDesktopDir(QString path) {
    path = QDir::cleanPath(path.trimmed());
    if(path.isEmpty()) {
        return false;
    }

    const QString home = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation));
    if(path == home) {
        path = QStringLiteral("$HOME");
    }
    else if(path.startsWith(home + QLatin1Char('/'))) {
        path = QStringLiteral("$HOME") + path.mid(home.length());
    }

    QString content = readUserDirsFile();
    const QString line = QStringLiteral("XDG_DESKTOP_DIR=\"") + path + QLatin1Char('"');
    if(content.contains(desktopDirRegex())) {
        content.replace(desktopDirRegex(), line);
    }
    else {
        if(!content.isEmpty() && !content.endsWith(QLatin1Char('\n'))) {
            content += QLatin1Char('\n');
        }
        content += line + QLatin1Char('\n');
    }

    const QString configDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    if(!QDir().mkpath(configDir)) {
        return false;
    }
    QSaveFile file(userDirsFilePath());
    if(!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    file.write(content.toLocal8Bit());
    return file.commit();
}

} // namespace NoctaliaDesktop
