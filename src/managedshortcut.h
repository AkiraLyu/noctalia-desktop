/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_MANAGEDSHORTCUT_H
#define NOCTALIA_DESKTOP_MANAGEDSHORTCUT_H

#include <QByteArray>
#include <QString>

#include <optional>

namespace NoctaliaDesktop {

struct ManagedShortcut {
    QString marker;
    QString uri;
    QString iconName;
};

enum class ShortcutWriteResult {
    Failed,
    Unchanged,
    Updated
};

std::optional<ManagedShortcut> readManagedShortcut(const QString& path, const char* markerKey);

ShortcutWriteResult writeManagedShortcut(
    const QString& path,
    const char* markerKey,
    const QString& expectedMarker,
    const QString& expectedUri,
    const QByteArray& contents);

bool removeManagedShortcut(
    const QString& path,
    const char* markerKey,
    const QString& expectedMarker,
    const QString& expectedUri);

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_MANAGEDSHORTCUT_H
