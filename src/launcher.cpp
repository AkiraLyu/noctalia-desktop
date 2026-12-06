/*
 * Copyright (C) 2014  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "launcher.h"

#include <QDesktopServices>
#include <QProcess>
#include <QUrl>

#include <cstring>
#include <utility>
#include <libfm-qt6/core/filepath.h>

namespace NoctaliaDesktop {

ExternalLauncher::ExternalLauncher()
    : Fm::FileLauncher() {
}

ExternalLauncher::~ExternalLauncher() = default;

bool ExternalLauncher::isSelfDesktopId(const char* appId) {
    if(!appId) {
        return false;
    }
    return std::strcmp(appId, "noctalia-desktop.desktop") == 0
           || std::strcmp(appId, "noctalia-desktop-pref.desktop") == 0;
}

bool ExternalLauncher::launchWithCustomCommand(const QString& command, const QStringList& targets) {
    QStringList parts = QProcess::splitCommand(command.trimmed());
    if(parts.isEmpty()) {
        return false;
    }
    const QString program = parts.takeFirst();
    parts.append(targets);
    return QProcess::startDetached(program, parts);
}

bool ExternalLauncher::openUrisExternally(const QStringList& uris, const QString& fileManagerOverride) {
    if(uris.isEmpty()) {
        return false;
    }

    if(!fileManagerOverride.trimmed().isEmpty()) {
        return launchWithCustomCommand(fileManagerOverride, uris);
    }

    Fm::GAppInfoPtr defaultApp{g_app_info_get_default_for_type("inode/directory", FALSE), false};
    if(defaultApp && !isSelfDesktopId(g_app_info_get_id(defaultApp.get()))) {
        QList<QByteArray> storage;
        storage.reserve(uris.size());
        for(const QString& uri : uris) {
            storage.append(uri.toUtf8());
        }
        GList* uriList = nullptr;
        for(const QByteArray& bytes : std::as_const(storage)) {
            uriList = g_list_append(uriList, const_cast<char*>(bytes.constData()));
        }
        GError* rawErr = nullptr;
        const gboolean launched = g_app_info_launch_uris(defaultApp.get(), uriList, nullptr, &rawErr);
        g_list_free(uriList);
        if(rawErr) {
            g_error_free(rawErr);
        }
        if(launched) {
            return true;
        }
    }

    bool anyOpened = false;
    for(const QString& uri : uris) {
        const QByteArray uriUtf8 = uri.toUtf8();
        if(g_app_info_launch_default_for_uri(uriUtf8.constData(), nullptr, nullptr)) {
            anyOpened = true;
            continue;
        }
        if(QDesktopServices::openUrl(QUrl(uri))) {
            anyOpened = true;
        }
    }
    return anyOpened;
}

bool ExternalLauncher::openFolder(GAppLaunchContext* ctx, const Fm::FileInfoList& folderInfos, Fm::GErrorPtr& err) {
    if(folderInfos.empty()) {
        return true;
    }

    QStringList uriTargets;
    uriTargets.reserve(static_cast<qsizetype>(folderInfos.size()));
    for(const auto& info : folderInfos) {
        if(!info) {
            continue;
        }
        auto uri = info->path().uri();
        if(uri) {
            uriTargets.append(QString::fromUtf8(uri.get()));
        }
    }

    if(!fileManagerOverride_.isEmpty()) {
        if(launchWithCustomCommand(fileManagerOverride_, uriTargets)) {
            return true;
        }
    }

    Fm::GAppInfoPtr defaultApp{g_app_info_get_default_for_type("inode/directory", FALSE), false};
    if(defaultApp && !isSelfDesktopId(g_app_info_get_id(defaultApp.get()))) {
        GList* files = nullptr;
        for(const auto& info : folderInfos) {
            if(!info) {
                continue;
            }
            // Keep the by-value FilePath alive across g_object_ref(); info->path() creates
            // a fresh refcount-1 GFile for directory children via dirPath_.child().
            const Fm::FilePath filePath = info->path();
            if(GFile* gfile = filePath.gfile().get()) {
                files = g_list_append(files, g_object_ref(gfile));
            }
        }
        if(files != nullptr) {
            GError* rawErr = nullptr;
            const gboolean ok = g_app_info_launch(defaultApp.get(), files, ctx, &rawErr);
            g_list_free_full(files, g_object_unref);
            if(ok) {
                return true;
            }
            if(rawErr) {
                g_error_free(rawErr);
            }
        }
    }

    bool allOk = true;
    for(const QString& uri : uriTargets) {
        const QByteArray uriUtf8 = uri.toUtf8();
        GError* rawErr = nullptr;
        if(g_app_info_launch_default_for_uri(uriUtf8.constData(), ctx, &rawErr)) {
            continue;
        }
        if(rawErr) {
            err = std::move(rawErr);
            rawErr = nullptr;
        }
        if(QDesktopServices::openUrl(QUrl(uri))) {
            err.reset();
        }
        else {
            allOk = false;
        }
    }
    return allOk;
}

} // namespace NoctaliaDesktop
