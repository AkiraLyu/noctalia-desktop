/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "shellbridge.h"

#include <QByteArray>
#include <QDir>
#include <QProcess>
#include <QStandardPaths>

#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace NoctaliaDesktop {

namespace {
constexpr char kCallerCwdSeparator = '\x1e';
} // namespace

QString NoctaliaBridge::resolveSocketPath() {
    const QByteArray runtime = qgetenv("XDG_RUNTIME_DIR");
    if(runtime.isEmpty()) {
        return QString();
    }
    QByteArray display = qgetenv("WAYLAND_DISPLAY");
    if(display.isEmpty()) {
        display = QByteArrayLiteral("wayland-0");
    }
    return QString::fromLocal8Bit(runtime)
           + QStringLiteral("/noctalia-")
           + QString::fromLocal8Bit(display)
           + QStringLiteral(".sock");
}

bool NoctaliaBridge::isSocketAvailable() {
    const QString path = resolveSocketPath();
    if(path.isEmpty()) {
        return false;
    }
    struct stat st{};
    if(::stat(path.toLocal8Bit().constData(), &st) != 0) {
        return false;
    }
    return S_ISSOCK(st.st_mode);
}

bool NoctaliaBridge::isCliAvailable() {
    return !QStandardPaths::findExecutable(QStringLiteral("noctalia")).isEmpty();
}

bool NoctaliaBridge::isAvailable() {
    return isSocketAvailable() || isCliAvailable();
}

bool NoctaliaBridge::sendCommand(const QString& command, const QString& callerCwd) {
    const QString trimmed = command.trimmed();
    if(trimmed.isEmpty()) {
        return false;
    }

    const QString socketPath = resolveSocketPath();
    const QByteArray pathBytes = socketPath.toLocal8Bit();
    if(!pathBytes.isEmpty() && static_cast<size_t>(pathBytes.size()) < sizeof(sockaddr_un::sun_path)) {
        const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if(fd >= 0) {
            sockaddr_un addr{};
            addr.sun_family = AF_UNIX;
            std::memcpy(addr.sun_path, pathBytes.constData(), static_cast<size_t>(pathBytes.size()) + 1);

            if(::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0) {
                QByteArray payload;
                const QString cwd = callerCwd.isEmpty() ? QDir::homePath() : callerCwd;
                if(QDir::isAbsolutePath(cwd)) {
                    payload.append(cwd.toUtf8());
                    payload.append(kCallerCwdSeparator);
                }
                payload.append(trimmed.toUtf8());

                qsizetype sent = 0;
                bool ok = true;
                while(sent < payload.size()) {
                    const ssize_t written = ::send(
                        fd,
                        payload.constData() + sent,
                        static_cast<size_t>(payload.size() - sent),
                        MSG_NOSIGNAL);
                    if(written < 0) {
                        if(errno == EINTR) {
                            continue;
                        }
                        ok = false;
                        break;
                    }
                    sent += static_cast<qsizetype>(written);
                }

                // Noctalia's IpcService reads until EOF on the client's write half.
                ::shutdown(fd, SHUT_WR);
                ::close(fd);
                if(ok) {
                    return true;
                }
            }
            else {
                ::close(fd);
            }
        }
    }

    const QString executable = QStandardPaths::findExecutable(QStringLiteral("noctalia"));
    if(executable.isEmpty()) {
        return false;
    }
    QStringList args;
    args << QStringLiteral("msg");
    args.append(QProcess::splitCommand(trimmed));
    return QProcess::startDetached(executable, args);
}

bool NoctaliaBridge::openWallpaperPicker() {
    return sendCommand(QStringLiteral("panel-open wallpaper"));
}

bool NoctaliaBridge::openWidgetsEditor() {
    return sendCommand(QStringLiteral("desktop-widgets-edit"));
}

bool NoctaliaBridge::toggleWidgetsVisibility() {
    return sendCommand(QStringLiteral("desktop-widgets-toggle"));
}

bool NoctaliaBridge::openShellSettings(const QString& section) {
    const QString cleaned = section.trimmed();
    if(cleaned.isEmpty()) {
        return sendCommand(QStringLiteral("settings-open"));
    }
    return sendCommand(QStringLiteral("settings-open ") + cleaned);
}

QVector<QRect> NoctaliaBridge::widgetExclusionRects(const QString& /*outputName*/) {
    return {};
}

} // namespace NoctaliaDesktop
