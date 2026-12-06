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
#include <QElapsedTimer>
#include <QProcess>
#include <QStandardPaths>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace NoctaliaDesktop {

namespace {

constexpr char kCallerCwdSeparator = '\x1e';
constexpr qsizetype kMaxReplyBytes = 16 * 1024;

int connectAndWrite(const QString& socketPath, const QString& command, const QString& callerCwd) {
    const QByteArray pathBytes = socketPath.toLocal8Bit();
    if(pathBytes.isEmpty() || static_cast<size_t>(pathBytes.size()) >= sizeof(sockaddr_un::sun_path)) {
        return -1;
    }

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if(fd < 0) {
        return -1;
    }

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, pathBytes.constData(), static_cast<size_t>(pathBytes.size()) + 1);

    if(::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return -1;
    }

    QByteArray payload;
    const QString cwd = callerCwd.isEmpty() ? QDir::homePath() : callerCwd;
    if(QDir::isAbsolutePath(cwd)) {
        payload.append(cwd.toUtf8());
        payload.append(kCallerCwdSeparator);
    }
    payload.append(command.toUtf8());

    qsizetype sent = 0;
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
            ::close(fd);
            return -1;
        }
        sent += static_cast<qsizetype>(written);
    }

    // Noctalia's IpcService reads until EOF on the client's write half.
    ::shutdown(fd, SHUT_WR);
    return fd;
}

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

    const int fd = connectAndWrite(resolveSocketPath(), trimmed, callerCwd);
    if(fd >= 0) {
        ::close(fd);
        return true;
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

QString NoctaliaBridge::queryCommand(const QString& command, int timeoutMs, const QString& callerCwd) {
    const QString trimmed = command.trimmed();
    if(trimmed.isEmpty()) {
        return QString();
    }

    const int fd = connectAndWrite(resolveSocketPath(), trimmed, callerCwd);
    if(fd < 0) {
        return QString();
    }

    const int budgetMs = std::clamp(timeoutMs, 10, 2000);
    QElapsedTimer timer;
    timer.start();

    QByteArray reply;
    char buf[1024];
    while(reply.size() < kMaxReplyBytes) {
        const qint64 elapsed = timer.elapsed();
        if(elapsed >= budgetMs) {
            break;
        }
        pollfd pfd{};
        pfd.fd = fd;
        pfd.events = POLLIN;
        const int remaining = static_cast<int>(budgetMs - elapsed);
        const int ready = ::poll(&pfd, 1, remaining);
        if(ready < 0) {
            if(errno == EINTR) {
                continue;
            }
            break;
        }
        if(ready == 0) {
            break;
        }
        const qsizetype maxRead = std::min<qsizetype>(sizeof(buf), kMaxReplyBytes - reply.size());
        const ssize_t n = ::read(fd, buf, static_cast<size_t>(maxRead));
        if(n > 0) {
            reply.append(buf, static_cast<qsizetype>(n));
            continue;
        }
        if(n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
            continue;
        }
        break;
    }

    ::close(fd);
    return QString::fromUtf8(reply).trimmed();
}

QString NoctaliaBridge::queryThemeMode() {
    const QString mode = queryCommand(QStringLiteral("theme-mode-get"), 120).toLower();
    if(mode == QLatin1String("dark") || mode == QLatin1String("light")) {
        return mode;
    }
    return QString();
}

QString NoctaliaBridge::queryColorScheme() {
    return queryCommand(QStringLiteral("color-scheme-get"), 120);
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
