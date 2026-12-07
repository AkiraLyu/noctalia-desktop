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

#include <QPointer>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <functional>
#include <libfm-qt6/filelauncher.h>

class QWidget;
class QWindow;

namespace NoctaliaDesktop {

struct FolderLaunchOptions {
    QString fileManagerOverride;
    bool preferNewWindow = false;
    QWindow* sourceWindow = nullptr;
    std::uint32_t inputSerial = 0;
};

// Delegates folder and virtual URI activation to the user's configured or XDG default
// file manager because noctalia-desktop intentionally omits built-in file browsing windows.
class ExternalLauncher : public Fm::FileLauncher {
public:
    explicit ExternalLauncher(std::function<bool(const Fm::FileInfoPtr&)> isManagedLink);
    ~ExternalLauncher() override;

    void setFileManagerOverride(const QString& command) { fileManagerOverride_ = command.trimmed(); }
    QString fileManagerOverride() const { return fileManagerOverride_; }

    // Associates the originating desktop widget so openFolder() can request Wayland
    // xdg_activation_v1 startup tokens without changing libfm-qt error-dialog parenting.
    void setSourceWidget(QWidget* widget) { sourceWidget_ = widget; }

    static bool openUrisExternally(const QStringList& uris, const QString& fileManagerOverride = QString());
    static bool openUrisExternally(const QStringList& uris, const FolderLaunchOptions& options);

protected:
    bool openFolder(GAppLaunchContext* ctx, const Fm::FileInfoList& folderInfos, Fm::GErrorPtr& err) override;
    ExecAction askExecFile(const Fm::FileInfoPtr& file) override;

private:
    static bool launchUrisWithToken(
        const QStringList& uris,
        const QString& fileManagerOverride,
        bool preferNewWindow,
        const QString& activationToken);
    static QString resolveTargetAppId(const QString& fileManagerOverride);
    static bool isSelfDesktopId(const char* appId);

    std::function<bool(const Fm::FileInfoPtr&)> isManagedLink_;
    QString fileManagerOverride_;
    QPointer<QWidget> sourceWidget_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_LAUNCHER_H
