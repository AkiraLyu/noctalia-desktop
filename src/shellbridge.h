/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_SHELLBRIDGE_H
#define NOCTALIA_DESKTOP_SHELLBRIDGE_H

#include <QRect>
#include <QString>
#include <QVector>

namespace NoctaliaDesktop {

// Thin IPC bridge to the running Noctalia Wayland shell.
// Protocol reference: noctalia/src/ipc/ipc_service.cpp and ipc_client.cpp.
class NoctaliaBridge {
public:
    static QString resolveSocketPath();
    static bool isSocketAvailable();
    static bool isCliAvailable();
    static bool isAvailable();

    static bool sendCommand(const QString& command, const QString& callerCwd = QString());

    static bool openWallpaperPicker();
    static bool openWidgetsEditor();
    static bool toggleWidgetsVisibility();
    static bool openShellSettings(const QString& section = QString());

    // Extension seam for Phase 4: return output-local geometry of Noctalia desktop widgets
    // so IconLayoutEngine and Wayland input regions avoid overlapping interactive widgets.
    static QVector<QRect> widgetExclusionRects(const QString& outputName);
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_SHELLBRIDGE_H
