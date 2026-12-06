/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_SCREENASSIGNMENTS_H
#define NOCTALIA_DESKTOP_SCREENASSIGNMENTS_H

#include "phase5core.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>

class QTimer;

namespace NoctaliaDesktop {

// Persists per-file display ownership in $XDG_CONFIG_HOME/noctalia-desktop/<profile>/screen-assignments.conf
// so icons keep their display across restarts and monitor disconnect/reconnect cycles.
class ScreenAssignmentStore : public QObject {
    Q_OBJECT
public:
    explicit ScreenAssignmentStore(QObject* parent = nullptr);
    ~ScreenAssignmentStore() override;

    void load(const QString& profileName);
    void save();

    QString filePath() const { return filePath_; }
    const QHash<QString, QString>& assignments() const { return assignments_; }

    QString assignedScreen(const QString& fileName) const;
    void assignFile(const QString& fileName, const QString& screenName);
    void assignFiles(const QStringList& fileNames, const QString& screenName);
    void renameFile(const QString& oldName, const QString& newName);
    void pruneMissing(const QString& desktopDir);

    bool isVisibleOnScreen(
        const QString& fileName,
        const QString& screenName,
        const QString& primaryScreenName,
        const QStringList& connectedScreens,
        MultiScreenPolicy policy) const;

Q_SIGNALS:
    void assignmentsChanged();

private:
    void scheduleSave();

    QString filePath_;
    QHash<QString, QString> assignments_;
    bool dirty_;
    QTimer* saveTimer_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_SCREENASSIGNMENTS_H
