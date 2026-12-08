/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "managedshortcut.h"

#include <QFile>
#include <QFileInfo>
#include <QTemporaryFile>

#include <cerrno>
#include <cstdio>
#include <memory>
#include <utility>

#include <fcntl.h>
#include <glib.h>
#include <sys/stat.h>
#include <unistd.h>

namespace NoctaliaDesktop {

namespace {

constexpr qint64 kMaxShortcutSize = 64 * 1024;

struct ShortcutFile {
    QByteArray bytes;
    dev_t device = 0;
    ino_t inode = 0;
    bool exists = false;

    bool operator==(const ShortcutFile& other) const = default;
};

std::optional<ShortcutFile> readShortcutFile(const QString& path) {
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if(fd < 0) {
        return errno == ENOENT ? std::optional{ShortcutFile{}} : std::nullopt;
    }
    QFile file;
    if(!file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        ::close(fd);
        return std::nullopt;
    }
    struct stat info{};
    if(::fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size > kMaxShortcutSize) {
        return std::nullopt;
    }
    QByteArray bytes = file.read(kMaxShortcutSize + 1);
    if(file.error() != QFileDevice::NoError || bytes.size() > kMaxShortcutSize) {
        return std::nullopt;
    }
    return ShortcutFile{std::move(bytes), info.st_dev, info.st_ino, true};
}

std::optional<ManagedShortcut> parseManagedShortcut(const QByteArray& bytes, const char* markerKey) {
    const std::unique_ptr<GKeyFile, decltype(&g_key_file_unref)> entry{g_key_file_new(), &g_key_file_unref};
    if(!g_key_file_load_from_data(entry.get(), bytes.constData(), bytes.size(), G_KEY_FILE_NONE, nullptr)
       || g_key_file_has_key(entry.get(), G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC, nullptr)) {
        return std::nullopt;
    }
    const auto value = [&entry](const char* key) {
        const std::unique_ptr<gchar, decltype(&g_free)> raw{
            g_key_file_get_string(entry.get(), G_KEY_FILE_DESKTOP_GROUP, key, nullptr), &g_free};
        return QString::fromUtf8(raw.get());
    };
    if(value(G_KEY_FILE_DESKTOP_KEY_TYPE) != QLatin1String(G_KEY_FILE_DESKTOP_TYPE_LINK)) {
        return std::nullopt;
    }
    ManagedShortcut shortcut{value(markerKey), value(G_KEY_FILE_DESKTOP_KEY_URL), value(G_KEY_FILE_DESKTOP_KEY_ICON)};
    if(shortcut.marker.isEmpty() || shortcut.uri.isEmpty()) {
        return std::nullopt;
    }
    return shortcut;
}

bool matchesShortcut(
    const QByteArray& bytes,
    const char* markerKey,
    const QString& expectedMarker,
    const QString& expectedUri) {
    const auto shortcut = parseManagedShortcut(bytes, markerKey);
    return shortcut && shortcut->marker == expectedMarker && shortcut->uri == expectedUri;
}

} // namespace

std::optional<ManagedShortcut> readManagedShortcut(const QString& path, const char* markerKey) {
    const auto file = readShortcutFile(path);
    return file && file->exists ? parseManagedShortcut(file->bytes, markerKey) : std::nullopt;
}

ShortcutWriteResult writeManagedShortcut(
    const QString& path,
    const char* markerKey,
    const QString& expectedMarker,
    const QString& expectedUri,
    const QByteArray& contents) {
    if(contents.size() > kMaxShortcutSize || !matchesShortcut(contents, markerKey, expectedMarker, expectedUri)) {
        return ShortcutWriteResult::Failed;
    }
    const auto existing = readShortcutFile(path);
    if(!existing || (existing->exists && !matchesShortcut(existing->bytes, markerKey, expectedMarker, expectedUri))) {
        return ShortcutWriteResult::Failed;
    }
    if(existing->bytes == contents) {
        return ShortcutWriteResult::Unchanged;
    }

    QTemporaryFile temporary(QFileInfo(path).absolutePath() + QStringLiteral("/.noctalia-shortcut-XXXXXX"));
    if(!temporary.open() || temporary.write(contents) != contents.size() || !temporary.flush()) {
        return ShortcutWriteResult::Failed;
    }

    if(existing->exists) {
        const QByteArray temporaryName = QFile::encodeName(temporary.fileName());
        const QByteArray targetName = QFile::encodeName(path);
        // Check the original file again before replacing its directory entry.
        if(temporaryName.isEmpty() || readShortcutFile(path) != existing
           || ::rename(temporaryName.constData(), targetName.constData()) != 0) {
            return ShortcutWriteResult::Failed;
        }
    }
    else if(!temporary.rename(path)) {
        return ShortcutWriteResult::Failed;
    }
    temporary.setAutoRemove(false);
    return ShortcutWriteResult::Updated;
}

bool removeManagedShortcut(
    const QString& path,
    const char* markerKey,
    const QString& expectedMarker,
    const QString& expectedUri) {
    const auto existing = readShortcutFile(path);
    return existing && existing->exists && matchesShortcut(existing->bytes, markerKey, expectedMarker, expectedUri)
           && readShortcutFile(path) == existing && QFile::remove(path);
}

} // namespace NoctaliaDesktop
