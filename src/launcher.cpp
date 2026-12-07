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

#include "phase5core.h"
#include "surface.h"

#include <QDesktopServices>
#include <QProcess>
#include <QProcessEnvironment>
#include <QUrl>
#include <QWidget>
#include <QWindow>

#include <cstring>
#include <memory>
#include <utility>

#include <gio/gdesktopappinfo.h>
#include <libfm-qt6/core/filepath.h>

namespace NoctaliaDesktop {

namespace {

bool launchResolvedCommand(const ResolvedLaunchCommand& cmd, const QString& activationToken) {
    if(!cmd.isValid()) {
        return false;
    }
    QProcess proc;
    proc.setProgram(cmd.program);
    proc.setArguments(cmd.arguments);
    if(!activationToken.isEmpty()) {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("XDG_ACTIVATION_TOKEN"), activationToken);
        env.insert(QStringLiteral("DESKTOP_STARTUP_ID"), activationToken);
        proc.setProcessEnvironment(env);
    }
    return proc.startDetached();
}

GAppLaunchContext* createLaunchContext(const QString& activationToken) {
    GAppLaunchContext* ctx = g_app_launch_context_new();
    if(ctx && !activationToken.isEmpty()) {
        const QByteArray tokenUtf8 = activationToken.toUtf8();
        g_app_launch_context_setenv(ctx, "XDG_ACTIVATION_TOKEN", tokenUtf8.constData());
        g_app_launch_context_setenv(ctx, "DESKTOP_STARTUP_ID", tokenUtf8.constData());
    }
    return ctx;
}

// Reads [Desktop Action new-window] (or NewWindow) Exec= when the action accepts target URIs/paths.
QString readNewWindowActionExec(GAppInfo* appInfo) {
    if(!appInfo || !G_IS_DESKTOP_APP_INFO(appInfo)) {
        return QString();
    }
    GDesktopAppInfo* desktopInfo = G_DESKTOP_APP_INFO(appInfo);
    const gchar* const* actions = g_desktop_app_info_list_actions(desktopInfo);
    if(!actions) {
        return QString();
    }
    QString matchedAction;
    for(int i = 0; actions[i] != nullptr; ++i) {
        const QString act = QString::fromUtf8(actions[i]);
        if(act.compare(QLatin1String("new-window"), Qt::CaseInsensitive) == 0
           || act.compare(QLatin1String("NewWindow"), Qt::CaseInsensitive) == 0) {
            matchedAction = act;
            break;
        }
    }
    if(matchedAction.isEmpty()) {
        return QString();
    }
    const char* filename = g_desktop_app_info_get_filename(desktopInfo);
    if(!filename || filename[0] == '\0') {
        return QString();
    }
    GKeyFile* kf = g_key_file_new();
    QString execLine;
    if(g_key_file_load_from_file(kf, filename, G_KEY_FILE_NONE, nullptr)) {
        const QByteArray group = QByteArrayLiteral("Desktop Action ") + matchedAction.toUtf8();
        if(gchar* rawExec = g_key_file_get_string(kf, group.constData(), "Exec", nullptr)) {
            const QString candidate = QString::fromUtf8(rawExec).trimmed();
            g_free(rawExec);
            if(FileManagerLaunchHelper::execLineHasTargetFieldCode(candidate)) {
                execLine = candidate;
            }
        }
    }
    g_key_file_free(kf);
    return execLine;
}

bool launchDefaultAppInNewWindow(
    GAppInfo* defaultApp,
    const QString& desktopId,
    const QStringList& uris,
    const QString& activationToken) {
    if(!defaultApp) {
        return false;
    }

    const char* rawCmd = g_app_info_get_commandline(defaultApp);
    const char* rawName = g_app_info_get_name(defaultApp);
    const QString appName = rawName ? QString::fromUtf8(rawName) : QString();
    QString iconName;
    if(GIcon* icon = g_app_info_get_icon(defaultApp)) {
        if(gchar* iconStr = g_icon_to_string(icon)) {
            iconName = QString::fromUtf8(iconStr);
            g_free(iconStr);
        }
    }

    if(rawCmd && rawCmd[0] != '\0') {
        const QString cmdLine = QString::fromUtf8(rawCmd);
        const ResolvedLaunchCommand cmd = FileManagerLaunchHelper::buildCommandFromExecLine(
            cmdLine,
            uris,
            desktopId,
            true,
            iconName,
            appName);
        if(cmd.isValid() && cmd.hasNewWindowFlag) {
            if(launchResolvedCommand(cmd, activationToken)) {
                return true;
            }
        }
    }

    const QString actionExec = readNewWindowActionExec(defaultApp);
    if(!actionExec.isEmpty()) {
        const ResolvedLaunchCommand cmd = FileManagerLaunchHelper::buildCommandFromExecLine(
            actionExec,
            uris,
            desktopId,
            false,
            iconName,
            appName);
        if(cmd.isValid() && launchResolvedCommand(cmd, activationToken)) {
            return true;
        }
    }

    return false;
}

} // namespace

ExternalLauncher::ExternalLauncher(std::function<bool(const Fm::FileInfoPtr&)> isManagedLink)
    : Fm::FileLauncher(),
      isManagedLink_(std::move(isManagedLink)),
      fileManagerOverride_(),
      sourceWidget_() {
}

ExternalLauncher::~ExternalLauncher() = default;

ExternalLauncher::ExecAction ExternalLauncher::askExecFile(const Fm::FileInfoPtr& file) {
    if(file && file->isDesktopEntry() && file->isShortcut() && isManagedLink_(file)) {
        // libfm-qt follows the parsed shortcut target without launching the desktop entry.
        return ExecAction::DIRECT_EXEC;
    }
    return Fm::FileLauncher::askExecFile(file);
}

bool ExternalLauncher::isSelfDesktopId(const char* appId) {
    if(!appId) {
        return false;
    }
    return std::strcmp(appId, "noctalia-desktop.desktop") == 0
           || std::strcmp(appId, "noctalia-desktop-pref.desktop") == 0;
}

QString ExternalLauncher::resolveTargetAppId(const QString& fileManagerOverride) {
    const QString trimmed = fileManagerOverride.trimmed();
    if(!trimmed.isEmpty()) {
        return FileManagerLaunchHelper::inferAppIdForProgram(trimmed);
    }
    Fm::GAppInfoPtr defaultApp{g_app_info_get_default_for_type("inode/directory", FALSE), false};
    if(defaultApp) {
        const char* rawId = g_app_info_get_id(defaultApp.get());
        if(rawId && !isSelfDesktopId(rawId)) {
            return FileManagerLaunchHelper::normalizeDesktopAppId(QString::fromUtf8(rawId));
        }
    }
    return QString();
}

bool ExternalLauncher::launchUrisWithToken(
    const QStringList& uris,
    const QString& fileManagerOverride,
    bool preferNewWindow,
    const QString& activationToken) {
    if(uris.isEmpty()) {
        return false;
    }

    const QString overrideTrimmed = fileManagerOverride.trimmed();
    if(!overrideTrimmed.isEmpty()) {
        const ResolvedLaunchCommand cmd = FileManagerLaunchHelper::buildCustomCommand(
            overrideTrimmed,
            uris,
            preferNewWindow);
        return launchResolvedCommand(cmd, activationToken);
    }

    Fm::GAppInfoPtr defaultApp{g_app_info_get_default_for_type("inode/directory", FALSE), false};
    if(defaultApp && !isSelfDesktopId(g_app_info_get_id(defaultApp.get()))) {
        const char* rawId = g_app_info_get_id(defaultApp.get());
        const QString desktopId = rawId ? QString::fromUtf8(rawId) : QString();
        if(preferNewWindow && launchDefaultAppInNewWindow(defaultApp.get(), desktopId, uris, activationToken)) {
            return true;
        }

        QList<QByteArray> storage;
        storage.reserve(uris.size());
        for(const QString& uri : uris) {
            storage.append(uri.toUtf8());
        }
        GList* uriList = nullptr;
        for(const QByteArray& bytes : std::as_const(storage)) {
            uriList = g_list_append(uriList, const_cast<char*>(bytes.constData()));
        }
        GAppLaunchContext* launchCtx = createLaunchContext(activationToken);
        GError* rawErr = nullptr;
        const gboolean launched = g_app_info_launch_uris(defaultApp.get(), uriList, launchCtx, &rawErr);
        if(launchCtx) {
            g_object_unref(launchCtx);
        }
        g_list_free(uriList);
        if(rawErr) {
            g_error_free(rawErr);
        }
        if(launched) {
            return true;
        }
    }

    GAppLaunchContext* launchCtx = createLaunchContext(activationToken);
    bool anyOpened = false;
    for(const QString& uri : uris) {
        const QByteArray uriUtf8 = uri.toUtf8();
        if(g_app_info_launch_default_for_uri(uriUtf8.constData(), launchCtx, nullptr)) {
            anyOpened = true;
            continue;
        }
        if(QDesktopServices::openUrl(QUrl(uri))) {
            anyOpened = true;
        }
    }
    if(launchCtx) {
        g_object_unref(launchCtx);
    }
    return anyOpened;
}

bool ExternalLauncher::openUrisExternally(const QStringList& uris, const QString& fileManagerOverride) {
    FolderLaunchOptions opts;
    opts.fileManagerOverride = fileManagerOverride;
    return openUrisExternally(uris, opts);
}

bool ExternalLauncher::openUrisExternally(const QStringList& uris, const FolderLaunchOptions& options) {
    if(uris.isEmpty()) {
        return false;
    }

    if(options.sourceWindow && DesktopSurface::isWaylandSession()) {
        struct DispatchState {
            bool returned = false;
            bool syncResult = true;
        };
        auto state = std::make_shared<DispatchState>();
        const QString overrideCmd = options.fileManagerOverride;
        const bool preferNew = options.preferNewWindow;
        const QString appId = resolveTargetAppId(overrideCmd);
        DesktopSurface::requestActivationToken(
            options.sourceWindow,
            appId,
            [uris, overrideCmd, preferNew, state](const QString& token) {
                const bool ok = launchUrisWithToken(uris, overrideCmd, preferNew, token);
                if(!state->returned) {
                    state->syncResult = ok;
                }
            },
            options.inputSerial);
        state->returned = true;
        return state->syncResult;
    }

    return launchUrisWithToken(uris, options.fileManagerOverride, options.preferNewWindow, QString());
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

    QWindow* srcWin = sourceWidget_ ? sourceWidget_->windowHandle() : nullptr;
    if(srcWin && DesktopSurface::isWaylandSession() && !uriTargets.isEmpty()) {
        FolderLaunchOptions opts;
        opts.fileManagerOverride = fileManagerOverride_;
        opts.preferNewWindow = false;
        opts.sourceWindow = srcWin;
        return openUrisExternally(uriTargets, opts);
    }

    if(!fileManagerOverride_.isEmpty()) {
        const ResolvedLaunchCommand cmd = FileManagerLaunchHelper::buildCustomCommand(
            fileManagerOverride_,
            uriTargets,
            false);
        if(launchResolvedCommand(cmd, QString())) {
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
