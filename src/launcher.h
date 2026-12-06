/*
 * Copyright (C) 2014  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_LAUNCHER_H
#define NOCTALIA_DESKTOP_LAUNCHER_H

#include <QString>
#include <QStringList>

#include <libfm-qt6/filelauncher.h>

namespace NoctaliaDesktop {

// Delegates folder and virtual URI activation to the user's configured or XDG default
// file manager because noctalia-desktop intentionally omits built-in file browsing windows.
class ExternalLauncher : public Fm::FileLauncher {
public:
    ExternalLauncher();
    ~ExternalLauncher() override;

    void setFileManagerOverride(const QString& command) { fileManagerOverride_ = command.trimmed(); }
    QString fileManagerOverride() const { return fileManagerOverride_; }

    static bool openUrisExternally(const QStringList& uris, const QString& fileManagerOverride = QString());

protected:
    bool openFolder(GAppLaunchContext* ctx, const Fm::FileInfoList& folderInfos, Fm::GErrorPtr& err) override;

private:
    static bool launchWithCustomCommand(const QString& command, const QStringList& targets);
    static bool isSelfDesktopId(const char* appId);

    QString fileManagerOverride_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_LAUNCHER_H
