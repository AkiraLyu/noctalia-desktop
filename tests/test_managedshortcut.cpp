/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "managedshortcut.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <cstdlib>
#include <iostream>

#include <sys/stat.h>
#include <unistd.h>

using namespace NoctaliaDesktop;

namespace {

int failures = 0;

void check(bool condition, const char* expression, int line) {
    if(!condition) {
        std::cerr << "FAIL line " << line << ": " << expression << '\n';
        ++failures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

} // namespace

int main() {
    const QTemporaryDir dir;
    if(!dir.isValid()) {
        return EXIT_FAILURE;
    }

    constexpr auto markerKey = "X-Noctalia-Desktop-Shortcut";
    const QString marker = QStringLiteral("home");
    const QString uri = QStringLiteral("file:///home/example");
    const QString path = dir.filePath(QStringLiteral("user-home.desktop"));
    const QByteArray contents = QByteArrayLiteral("[Desktop Entry]\nType=Link\nURL=file:///home/example\n"
                                                  "X-Noctalia-Desktop-Shortcut=home\nName=Home\n");
    const QByteArray updated = contents + QByteArrayLiteral("Icon=user-home\n");
    const auto publish = [&](const QByteArray& bytes) { return writeManagedShortcut(path, markerKey, marker, uri, bytes); };
    const auto remove = [&] { return removeManagedShortcut(path, markerKey, marker, uri); };

    CHECK(publish(contents) == ShortcutWriteResult::Updated);
    CHECK(readFile(path) == contents);
    CHECK(publish(contents) == ShortcutWriteResult::Unchanged);
    CHECK(publish(updated) == ShortcutWriteResult::Updated);
    CHECK(readFile(path) == updated);
    const auto entry = readManagedShortcut(path, markerKey);
    CHECK(entry && entry->marker == marker && entry->uri == uri && entry->iconName == QLatin1String("user-home"));
    CHECK(remove());
    CHECK(!QFile::exists(path));

    const QByteArray unowned[] = {
        QByteArrayLiteral("User data\n"),
        QByteArrayLiteral("[Desktop Entry]\nType=Link\nURL=file:///home/example\nName=Personal link\n"),
        contents + QByteArrayLiteral("Exec=\n"),
        QByteArray(contents).replace("Shortcut=home", "Shortcut=other"),
        QByteArray(contents).replace("file:///home/example", "file:///home/other"),
    };
    for(const auto& bytes : unowned) {
        CHECK(writeFile(path, bytes));
        CHECK(publish(updated) == ShortcutWriteResult::Failed);
        CHECK(!remove());
        CHECK(readFile(path) == bytes);
        CHECK(QFile::remove(path));
    }

    const QString referent = dir.filePath(QStringLiteral("original.desktop"));
    CHECK(writeFile(referent, contents));
    CHECK(QFile::link(referent, path));
    CHECK(publish(updated) == ShortcutWriteResult::Failed);
    CHECK(!remove());
    CHECK(!readManagedShortcut(path, markerKey));
    CHECK(QFileInfo(path).isSymLink());
    CHECK(readFile(referent) == contents);
    CHECK(QFile::remove(referent));
    CHECK(publish(contents) == ShortcutWriteResult::Failed);
    CHECK(!remove());
    CHECK(QFileInfo(path).isSymLink());
    CHECK(QFile::remove(path));

    CHECK(::mkfifo(QFile::encodeName(path).constData(), 0600) == 0);
    CHECK(publish(contents) == ShortcutWriteResult::Failed);
    CHECK(!remove());
    CHECK(QFile::remove(path));

    CHECK(QDir().mkdir(path));
    CHECK(publish(contents) == ShortcutWriteResult::Failed);
    CHECK(!remove());
    CHECK(QFileInfo(path).isDir());

    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
