/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_PHASE5CORE_H
#define NOCTALIA_DESKTOP_PHASE5CORE_H

#include <QColor>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace NoctaliaDesktop {

enum class FileDropTarget {
    Folder,
    Volume,
    Trash
};

Qt::DropAction fileDropAction(
    FileDropTarget target,
    Qt::DropActions offered,
    Qt::DropAction current,
    Qt::KeyboardModifiers modifiers);

enum class MultiScreenPolicy {
    Independent, // Each file belongs exclusively to one display; disconnected displays fall back to primary
    PrimaryOnly, // All desktop icons appear only on the primary display
    Mirror       // Every connected display mirrors all desktop icons
};

struct ColorTagDef {
    QString id;          // Canonical English tag name stored in user.xdg.tags (e.g. "Red")
    QString displayName; // Human-readable label
    QColor color;        // macOS Finder tag dot color
};

// Pure multi-monitor ownership resolution (unit-testable without GUI/QScreen).
class ScreenAssignmentResolver {
public:
    static QString policyToString(MultiScreenPolicy policy);
    static MultiScreenPolicy policyFromString(const QString& str);

    // Determines whether fileName should be visible on screenName given the active policy,
    // current primary output, currently connected outputs, and persisted file -> screen map.
    // Files assigned to a temporarily disconnected monitor fall back to primaryScreenName
    // without erasing their saved assignment.
    static bool isFileVisibleOnScreen(
        const QString& fileName,
        const QString& screenName,
        const QString& primaryScreenName,
        const QStringList& connectedScreens,
        MultiScreenPolicy policy,
        const QHash<QString, QString>& assignments);

    // Generates a unique folder name inside existingNames (e.g. "New Folder With Items",
    // "New Folder With Items 2", ...).
    static QString uniqueFolderName(
        const QString& baseName,
        const QStringList& existingNames);
};

// Pure helpers + Linux user.xdg.tags xattr read/write for macOS-style color tags.
// Compatible with Phase 3 Desktop Stacks (StackGroupBy::Tags) and KDE Dolphin/Baloo.
class FileTagUtils {
public:
    static const QVector<ColorTagDef>& presetColorTags();
    static QVector<ColorTagDef> extractColorTags(const QStringList& tags, int maxCount = 3);
    static bool isPresetColorTag(const QString& tagName, QString* outCanonicalId = nullptr);

    static QStringList parseTags(const QString& rawTags);
    static QString joinTags(const QStringList& tags);
    static bool containsTag(const QStringList& tags, const QString& tagName);
    static QStringList toggleTag(const QStringList& existing, const QString& tagName);
    static QStringList setTagPresent(const QStringList& existing, const QString& tagName, bool present);
    static QStringList clearColorTags(const QStringList& existing);

    static QStringList applySharedTagEdit(
        const QStringList& currentTags,
        const QStringList& originalSharedTags,
        const QStringList& editedSharedTags);

    static QStringList readNativeTags(const QString& localFilePath, QString* outError = nullptr);
    static bool writeNativeTags(
        const QString& localFilePath,
        const QStringList& tags,
        QString* outError = nullptr);
};

struct ResolvedLaunchCommand {
    QString program;
    QStringList arguments;
    bool insertedNewWindowFlag = false;
    bool hasNewWindowFlag = false;

    bool isValid() const { return !program.isEmpty(); }
};

// Pure helpers for constructing external file-manager commands (e.g. spring-loaded
// folders opening a fresh window on the active Wayland workspace) and resolving
// xdg_activation_v1 app_ids.
class FileManagerLaunchHelper {
public:
    static QString normalizeDesktopAppId(const QString& desktopId);
    static QString inferAppIdForProgram(const QString& programOrCommand);
    static QString newWindowFlagFor(const QString& desktopId, const QString& programName);
    static bool execLineHasTargetFieldCode(const QString& execLine);

    static ResolvedLaunchCommand buildCommandFromExecLine(
        const QString& execLine,
        const QStringList& targets,
        const QString& desktopId = QString(),
        bool preferNewWindow = false,
        const QString& iconName = QString(),
        const QString& appName = QString());

    static ResolvedLaunchCommand buildCustomCommand(
        const QString& commandLine,
        const QStringList& targets,
        bool preferNewWindow = false);
};

// Pure helpers for shortening libfm-qt "Create New" template labels from
// "<name>.<ext> (<MIME description>)" down to "<name>" while preserving extensions
// whenever two templates in the same menu share the same stem.
class TemplateLabelUtils {
public:
    static QString stripTrailingMimeDescription(const QString& rawLabel);
    static QString stripFileExtension(const QString& displayName);
    static QStringList formatMenuLabels(
        const QStringList& rawLabels,
        const QHash<QString, QString>& knownDisplayNameByRaw = {});
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_PHASE5CORE_H
