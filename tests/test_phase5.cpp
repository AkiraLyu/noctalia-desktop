/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "phase5core.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>

using namespace NoctaliaDesktop;

namespace {

int g_failures = 0;

void check(bool cond, const char* expr, int line) {
    if(!cond) {
        std::cerr << "FAIL line " << line << ": " << expr << '\n';
        ++g_failures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

void testDropActionNegotiation() {
    constexpr auto copyMove = Qt::CopyAction | Qt::MoveAction;
    constexpr auto all = copyMove | Qt::LinkAction;
    constexpr auto linkModifiers = Qt::ControlModifier | Qt::ShiftModifier;

    CHECK(fileDropAction(FileDropTarget::Folder, Qt::CopyAction, Qt::CopyAction, Qt::NoModifier) == Qt::CopyAction);
    CHECK(fileDropAction(FileDropTarget::Folder, all, Qt::CopyAction, Qt::NoModifier) == Qt::CopyAction);
    CHECK(fileDropAction(FileDropTarget::Folder, all, Qt::MoveAction, Qt::NoModifier) == Qt::MoveAction);
    CHECK(fileDropAction(FileDropTarget::Folder, all, Qt::CopyAction, Qt::ShiftModifier) == Qt::MoveAction);
    CHECK(fileDropAction(FileDropTarget::Folder, all, Qt::MoveAction, Qt::ControlModifier) == Qt::CopyAction);
    CHECK(fileDropAction(FileDropTarget::Folder, all, Qt::CopyAction, linkModifiers) == Qt::LinkAction);
    CHECK(fileDropAction(FileDropTarget::Folder, Qt::CopyAction, Qt::CopyAction, Qt::ShiftModifier) == Qt::IgnoreAction);
    CHECK(fileDropAction(FileDropTarget::Folder, Qt::MoveAction, Qt::MoveAction, Qt::ControlModifier) == Qt::IgnoreAction);
    CHECK(fileDropAction(FileDropTarget::Folder, copyMove, Qt::CopyAction, linkModifiers) == Qt::IgnoreAction);
    CHECK(fileDropAction(FileDropTarget::Folder, all, Qt::TargetMoveAction, Qt::NoModifier) == Qt::IgnoreAction);

    CHECK(fileDropAction(FileDropTarget::Volume, copyMove, Qt::MoveAction, Qt::NoModifier) == Qt::CopyAction);
    CHECK(fileDropAction(FileDropTarget::Volume, copyMove, Qt::CopyAction, Qt::ShiftModifier) == Qt::MoveAction);
    CHECK(fileDropAction(FileDropTarget::Volume, Qt::CopyAction, Qt::CopyAction, Qt::ShiftModifier) == Qt::IgnoreAction);
    CHECK(fileDropAction(FileDropTarget::Volume, Qt::MoveAction, Qt::MoveAction, Qt::NoModifier) == Qt::IgnoreAction);
    CHECK(fileDropAction(FileDropTarget::Volume, all, Qt::LinkAction, linkModifiers) == Qt::IgnoreAction);

    CHECK(fileDropAction(FileDropTarget::Trash, copyMove, Qt::CopyAction, Qt::NoModifier) == Qt::MoveAction);
    CHECK(fileDropAction(FileDropTarget::Trash, Qt::CopyAction, Qt::CopyAction, Qt::NoModifier) == Qt::IgnoreAction);
    CHECK(fileDropAction(FileDropTarget::Trash, all, Qt::MoveAction, Qt::ControlModifier) == Qt::IgnoreAction);
}

void testPolicyStringRoundTrip() {
    CHECK(ScreenAssignmentResolver::policyToString(MultiScreenPolicy::Independent) == QLatin1String("independent"));
    CHECK(ScreenAssignmentResolver::policyToString(MultiScreenPolicy::PrimaryOnly) == QLatin1String("primary-only"));
    CHECK(ScreenAssignmentResolver::policyToString(MultiScreenPolicy::Mirror) == QLatin1String("mirror"));

    CHECK(ScreenAssignmentResolver::policyFromString(QStringLiteral("independent")) == MultiScreenPolicy::Independent);
    CHECK(ScreenAssignmentResolver::policyFromString(QStringLiteral("primary-only")) == MultiScreenPolicy::PrimaryOnly);
    CHECK(ScreenAssignmentResolver::policyFromString(QStringLiteral("PRIMARY")) == MultiScreenPolicy::PrimaryOnly);
    CHECK(ScreenAssignmentResolver::policyFromString(QStringLiteral("mirror")) == MultiScreenPolicy::Mirror);
    CHECK(ScreenAssignmentResolver::policyFromString(QStringLiteral("clone")) == MultiScreenPolicy::Mirror);
    CHECK(ScreenAssignmentResolver::policyFromString(QStringLiteral("all")) == MultiScreenPolicy::Mirror);
    CHECK(ScreenAssignmentResolver::policyFromString(QStringLiteral("unknown")) == MultiScreenPolicy::Independent);
}

void testMultiScreenVisibility() {
    const QStringList dual = {QStringLiteral("eDP-1"), QStringLiteral("HDMI-A-1")};
    const QStringList single = {QStringLiteral("eDP-1")};
    const QHash<QString, QString> assignments = {
        {QStringLiteral("secondary.txt"), QStringLiteral("HDMI-A-1")},
        {QStringLiteral("docked.pdf"), QStringLiteral("DP-2")},
        {QStringLiteral("primary.png"), QStringLiteral("eDP-1")},
    };

    // Single screen: every policy exposes all files.
    CHECK(ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("secondary.txt"), QStringLiteral("eDP-1"), QStringLiteral("eDP-1"),
        single, MultiScreenPolicy::Independent, assignments));
    CHECK(ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("secondary.txt"), QStringLiteral("eDP-1"), QStringLiteral("eDP-1"),
        single, MultiScreenPolicy::PrimaryOnly, assignments));

    // Mirror: every display sees every file regardless of saved assignment.
    CHECK(ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("secondary.txt"), QStringLiteral("eDP-1"), QStringLiteral("eDP-1"),
        dual, MultiScreenPolicy::Mirror, assignments));
    CHECK(ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("primary.png"), QStringLiteral("HDMI-A-1"), QStringLiteral("eDP-1"),
        dual, MultiScreenPolicy::Mirror, assignments));

    // PrimaryOnly: only primary shows files; secondary stays clean.
    CHECK(ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("secondary.txt"), QStringLiteral("eDP-1"), QStringLiteral("eDP-1"),
        dual, MultiScreenPolicy::PrimaryOnly, assignments));
    CHECK(!ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("secondary.txt"), QStringLiteral("HDMI-A-1"), QStringLiteral("eDP-1"),
        dual, MultiScreenPolicy::PrimaryOnly, assignments));

    // Independent: exclusive per-display ownership.
    CHECK(ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("secondary.txt"), QStringLiteral("HDMI-A-1"), QStringLiteral("eDP-1"),
        dual, MultiScreenPolicy::Independent, assignments));
    CHECK(!ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("secondary.txt"), QStringLiteral("eDP-1"), QStringLiteral("eDP-1"),
        dual, MultiScreenPolicy::Independent, assignments));

    // Unassigned files belong on primary.
    CHECK(ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("unassigned.md"), QStringLiteral("eDP-1"), QStringLiteral("eDP-1"),
        dual, MultiScreenPolicy::Independent, assignments));
    CHECK(!ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("unassigned.md"), QStringLiteral("HDMI-A-1"), QStringLiteral("eDP-1"),
        dual, MultiScreenPolicy::Independent, assignments));

    // Temporarily disconnected monitor (DP-2) falls back to primary without erasing assignment.
    CHECK(ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("docked.pdf"), QStringLiteral("eDP-1"), QStringLiteral("eDP-1"),
        dual, MultiScreenPolicy::Independent, assignments));
    CHECK(!ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("docked.pdf"), QStringLiteral("HDMI-A-1"), QStringLiteral("eDP-1"),
        dual, MultiScreenPolicy::Independent, assignments));

    // Reconnecting DP-2 restores ownership to DP-2 and hides it from primary.
    const QStringList triple = {QStringLiteral("eDP-1"), QStringLiteral("HDMI-A-1"), QStringLiteral("DP-2")};
    CHECK(!ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("docked.pdf"), QStringLiteral("eDP-1"), QStringLiteral("eDP-1"),
        triple, MultiScreenPolicy::Independent, assignments));
    CHECK(ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("docked.pdf"), QStringLiteral("DP-2"), QStringLiteral("eDP-1"),
        triple, MultiScreenPolicy::Independent, assignments));

    // Invalid primary name falls back to first connected screen.
    CHECK(ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("unassigned.md"), QStringLiteral("eDP-1"), QStringLiteral("MISSING-0"),
        dual, MultiScreenPolicy::Independent, assignments));
    CHECK(!ScreenAssignmentResolver::isFileVisibleOnScreen(
        QStringLiteral("unassigned.md"), QStringLiteral("HDMI-A-1"), QStringLiteral("MISSING-0"),
        dual, MultiScreenPolicy::Independent, assignments));
}

void testUniqueFolderName() {
    CHECK(ScreenAssignmentResolver::uniqueFolderName(
              QStringLiteral("New Folder With Items"), {})
          == QLatin1String("New Folder With Items"));

    CHECK(ScreenAssignmentResolver::uniqueFolderName(
              QStringLiteral("New Folder With Items"),
              {QStringLiteral("New Folder With Items")})
          == QLatin1String("New Folder With Items 2"));

    CHECK(ScreenAssignmentResolver::uniqueFolderName(
              QStringLiteral("New Folder With Items"),
              {QStringLiteral("New Folder With Items"),
               QStringLiteral("New Folder With Items 2"),
               QStringLiteral("New Folder With Items 3")})
          == QLatin1String("New Folder With Items 4"));

    // Blank base name falls back cleanly.
    CHECK(ScreenAssignmentResolver::uniqueFolderName(QStringLiteral("   "), {})
          == QLatin1String("New Folder With Items"));
}

void testColorTagHelpers() {
    const auto& presets = FileTagUtils::presetColorTags();
    CHECK(presets.size() == 7);

    QString canonical;
    CHECK(FileTagUtils::isPresetColorTag(QStringLiteral("red"), &canonical) && canonical == QLatin1String("Red"));
    CHECK(FileTagUtils::isPresetColorTag(QStringLiteral("grey"), &canonical) && canonical == QLatin1String("Gray"));
    CHECK(FileTagUtils::isPresetColorTag(QStringLiteral("蓝色"), &canonical) && canonical == QLatin1String("Blue"));
    CHECK(FileTagUtils::isPresetColorTag(QStringLiteral("紫色"), &canonical) && canonical == QLatin1String("Purple"));
    CHECK(!FileTagUtils::isPresetColorTag(QStringLiteral("Work")));

    // Parse deduplicates color aliases and preserves custom tags.
    const QStringList parsed = FileTagUtils::parseTags(QStringLiteral(" Work , red , 红色 , Blue , Green , Yellow , Invoice "));
    CHECK(parsed.size() == 6);
    CHECK(FileTagUtils::containsTag(parsed, QStringLiteral("Red")));
    CHECK(FileTagUtils::containsTag(parsed, QStringLiteral("work")));

    // Extract at most 3 deduplicated color tags in order.
    const auto dots = FileTagUtils::extractColorTags(parsed, 3);
    CHECK(dots.size() == 3);
    CHECK(dots[0].id == QLatin1String("Red"));
    CHECK(dots[1].id == QLatin1String("Blue"));
    CHECK(dots[2].id == QLatin1String("Green"));

    // setTagPresent deduplicates existing duplicate aliases and canonicalizes name.
    const QStringList withDupes = {QStringLiteral("红色"), QStringLiteral("red"), QStringLiteral("ProjectA")};
    const QStringList ensured = FileTagUtils::setTagPresent(withDupes, QStringLiteral("Red"), true);
    CHECK(ensured == QStringList({QStringLiteral("Red"), QStringLiteral("ProjectA")}));

    // toggleTag removes matching color alias while keeping custom tags.
    const QStringList toggledOff = FileTagUtils::toggleTag(ensured, QStringLiteral("red"));
    CHECK(toggledOff == QStringList({QStringLiteral("ProjectA")}));

    const QStringList toggledOn = FileTagUtils::toggleTag(toggledOff, QStringLiteral("Orange"));
    CHECK(toggledOn == QStringList({QStringLiteral("ProjectA"), QStringLiteral("Orange")}));

    // clearColorTags keeps non-color custom tags intact.
    const QStringList mixed = {QStringLiteral("Red"), QStringLiteral("Client"), QStringLiteral("黄色"), QStringLiteral("Urgent")};
    CHECK(FileTagUtils::clearColorTags(mixed) == QStringList({QStringLiteral("Client"), QStringLiteral("Urgent")}));
}

void testSharedTagEdits() {
    const auto tags = [](const char* text) {
        return FileTagUtils::parseTags(QString::fromUtf8(text));
    };
    const auto shared = tags("Work");
    const auto added = tags("Work,Urgent");
    CHECK(FileTagUtils::applySharedTagEdit(tags("Red,Work"), shared, added) == tags("Red,Work,Urgent"));
    CHECK(FileTagUtils::applySharedTagEdit(tags("Blue,Work"), shared, added) == tags("Blue,Work,Urgent"));
    CHECK(FileTagUtils::applySharedTagEdit(tags("Blue,work,Local"), shared, {}) == tags("Blue,Local"));
    CHECK(FileTagUtils::applySharedTagEdit(tags("Red,Local"), shared, added) == tags("Red,Local,Urgent"));

    const auto current = tags("Blue,work,URGENT,灰色");
    CHECK(FileTagUtils::applySharedTagEdit(current, tags("Work,Gray"), tags("grey,Work,Urgent")) == current);
}

void testNativeXattrRoundTrip() {
    QTemporaryDir tempDir;
    CHECK(tempDir.isValid());
    if(!tempDir.isValid()) {
        return;
    }
    const QString filePath = tempDir.filePath(QStringLiteral("tagged-sample.txt"));
    QFile f(filePath);
    CHECK(f.open(QIODevice::WriteOnly));
    f.write("hello noctalia\n");
    f.close();

    QString err;
    const QStringList initial = {QStringLiteral("Red"), QStringLiteral("Blue"), QStringLiteral("DesignNote")};
    if(!FileTagUtils::writeNativeTags(filePath, initial, &err)) {
        // Gracefully skip on filesystems that disallow user.* xattrs (e.g. certain tmpfs configs).
        const QString notSupp = QString::fromLocal8Bit(std::strerror(EOPNOTSUPP));
        if(err == notSupp) {
            std::cout << "SKIP native xattr round-trip: " << err.toStdString() << '\n';
            return;
        }
        std::cerr << "FAIL writeNativeTags: " << err.toStdString() << '\n';
        ++g_failures;
        return;
    }

    const QStringList readBack = FileTagUtils::readNativeTags(filePath);
    CHECK(readBack == initial);

    // Clear color tags -> custom tag persists.
    const QStringList remaining = FileTagUtils::clearColorTags(readBack);
    CHECK(FileTagUtils::writeNativeTags(filePath, remaining, &err));
    CHECK(FileTagUtils::readNativeTags(filePath) == QStringList({QStringLiteral("DesignNote")}));

    // Writing empty list removes the xattr cleanly, and repeating succeeds (ENODATA ignored).
    CHECK(FileTagUtils::writeNativeTags(filePath, {}, &err));
    CHECK(FileTagUtils::readNativeTags(filePath, &err).isEmpty());
    CHECK(err.isEmpty());
    CHECK(FileTagUtils::writeNativeTags(filePath, {}, &err));

    CHECK(FileTagUtils::readNativeTags(tempDir.filePath(QStringLiteral("missing.txt")), &err).isEmpty());
    CHECK(!err.isEmpty());
}

void testFileManagerLaunchHelper() {
    CHECK(FileManagerLaunchHelper::normalizeDesktopAppId(QStringLiteral("org.kde.dolphin.desktop"))
          == QLatin1String("org.kde.dolphin"));
    CHECK(FileManagerLaunchHelper::normalizeDesktopAppId(QStringLiteral("org.gnome.Nautilus.DESKTOP"))
          == QLatin1String("org.gnome.Nautilus"));
    CHECK(FileManagerLaunchHelper::normalizeDesktopAppId(QStringLiteral("pcmanfm-qt"))
          == QLatin1String("pcmanfm-qt"));

    CHECK(FileManagerLaunchHelper::inferAppIdForProgram(QStringLiteral("/usr/bin/dolphin --split"))
          == QLatin1String("org.kde.dolphin"));
    CHECK(FileManagerLaunchHelper::inferAppIdForProgram(QStringLiteral("env QT_SCALE_FACTOR=1 nautilus"))
          == QLatin1String("org.gnome.Nautilus"));
    CHECK(FileManagerLaunchHelper::inferAppIdForProgram(QStringLiteral("flatpak run --file-forwarding org.kde.dolphin"))
          == QLatin1String("org.kde.dolphin"));
    CHECK(FileManagerLaunchHelper::inferAppIdForProgram(QStringLiteral("my-custom-fm"))
          .isEmpty());
    CHECK(FileManagerLaunchHelper::inferAppIdForProgram(QStringLiteral("sh -c 'dolphin \"$@\"'"))
          .isEmpty());

    CHECK(FileManagerLaunchHelper::newWindowFlagFor(QStringLiteral("org.kde.dolphin.desktop"), QStringLiteral("dolphin"))
          == QLatin1String("--new-window"));
    CHECK(FileManagerLaunchHelper::newWindowFlagFor(QString(), QStringLiteral("/usr/bin/pcmanfm-qt"))
          == QLatin1String("--new-window"));
    CHECK(FileManagerLaunchHelper::newWindowFlagFor(QStringLiteral("org.gnome.Nautilus.desktop"), QStringLiteral("nautilus"))
          == QLatin1String("--new-window"));
    CHECK(FileManagerLaunchHelper::newWindowFlagFor(QStringLiteral("thunar.desktop"), QStringLiteral("thunar"))
          .isEmpty());

    CHECK(FileManagerLaunchHelper::execLineHasTargetFieldCode(QStringLiteral("dolphin %u")));
    CHECK(FileManagerLaunchHelper::execLineHasTargetFieldCode(QStringLiteral("myfm --dir=%F")));
    CHECK(!FileManagerLaunchHelper::execLineHasTargetFieldCode(QStringLiteral("dolphin --new-window")));
    CHECK(!FileManagerLaunchHelper::execLineHasTargetFieldCode(QStringLiteral("dolphin %%u")));

    const QStringList singleUri = {QStringLiteral("file:///home/akira/Desktop/Work%20Docs")};

    // Dolphin Exec=dolphin %u with preferNewWindow=true -> inserts --new-window
    const ResolvedLaunchCommand dolphinNew = FileManagerLaunchHelper::buildCommandFromExecLine(
        QStringLiteral("dolphin %u"),
        singleUri,
        QStringLiteral("org.kde.dolphin.desktop"),
        true);
    CHECK(dolphinNew.isValid());
    CHECK(dolphinNew.program == QLatin1String("dolphin"));
    CHECK(dolphinNew.insertedNewWindowFlag);
    CHECK(dolphinNew.hasNewWindowFlag);
    CHECK(dolphinNew.arguments == QStringList({QStringLiteral("--new-window"), singleUri.constFirst()}));

    // Dolphin with preferNewWindow=false -> preserves tab-reuse behavior
    const ResolvedLaunchCommand dolphinTab = FileManagerLaunchHelper::buildCommandFromExecLine(
        QStringLiteral("dolphin %u"),
        singleUri,
        QStringLiteral("org.kde.dolphin.desktop"),
        false);
    CHECK(!dolphinTab.insertedNewWindowFlag);
    CHECK(!dolphinTab.hasNewWindowFlag);
    CHECK(dolphinTab.arguments == singleUri);

    // Avoid duplicating existing --new-window or short-flag aliases (-n for pcmanfm-qt, -w for nautilus)
    const ResolvedLaunchCommand dolphinDup = FileManagerLaunchHelper::buildCustomCommand(
        QStringLiteral("dolphin --new-window --split"),
        singleUri,
        true);
    CHECK(!dolphinDup.insertedNewWindowFlag);
    CHECK(dolphinDup.hasNewWindowFlag);
    CHECK(dolphinDup.arguments == QStringList({QStringLiteral("--new-window"), QStringLiteral("--split"), singleUri.constFirst()}));

    const ResolvedLaunchCommand pcmanShort = FileManagerLaunchHelper::buildCustomCommand(
        QStringLiteral("pcmanfm-qt -n"),
        singleUri,
        true);
    CHECK(!pcmanShort.insertedNewWindowFlag);
    CHECK(pcmanShort.hasNewWindowFlag);
    CHECK(pcmanShort.arguments == QStringList({QStringLiteral("-n"), singleUri.constFirst()}));

    const ResolvedLaunchCommand nautilusShort = FileManagerLaunchHelper::buildCustomCommand(
        QStringLiteral("nautilus -w"),
        singleUri,
        true);
    CHECK(!nautilusShort.insertedNewWindowFlag);
    CHECK(nautilusShort.hasNewWindowFlag);

    // env and flatpak wrappers inject --new-window after the actual binary / app ref
    const ResolvedLaunchCommand envDolphin = FileManagerLaunchHelper::buildCommandFromExecLine(
        QStringLiteral("env KDE_FULL_SESSION=true /usr/bin/dolphin %U"),
        singleUri,
        QStringLiteral("org.kde.dolphin.desktop"),
        true);
    CHECK(envDolphin.program == QLatin1String("env"));
    CHECK(envDolphin.insertedNewWindowFlag);
    CHECK(envDolphin.arguments == QStringList({
        QStringLiteral("KDE_FULL_SESSION=true"),
        QStringLiteral("/usr/bin/dolphin"),
        QStringLiteral("--new-window"),
        singleUri.constFirst(),
    }));

    const ResolvedLaunchCommand flatpakDolphin = FileManagerLaunchHelper::buildCommandFromExecLine(
        QStringLiteral("/usr/bin/flatpak run --branch=stable --file-forwarding org.kde.dolphin @@u %u @@"),
        singleUri,
        QStringLiteral("org.kde.dolphin.desktop"),
        true);
    CHECK(flatpakDolphin.program == QLatin1String("/usr/bin/flatpak"));
    CHECK(flatpakDolphin.insertedNewWindowFlag);
    CHECK(flatpakDolphin.arguments == QStringList({
        QStringLiteral("run"),
        QStringLiteral("--branch=stable"),
        QStringLiteral("--file-forwarding"),
        QStringLiteral("org.kde.dolphin"),
        QStringLiteral("--new-window"),
        QStringLiteral("@@u"),
        singleUri.constFirst(),
        QStringLiteral("@@"),
    }));

    // Shell wrappers are left untouched (never inject flags into sh -c)
    const ResolvedLaunchCommand shWrap = FileManagerLaunchHelper::buildCustomCommand(
        QStringLiteral("sh -c 'dolphin \"$1\"' _"),
        singleUri,
        true);
    CHECK(!shWrap.insertedNewWindowFlag);
    CHECK(!shWrap.hasNewWindowFlag);
    CHECK(shWrap.arguments.last() == singleUri.constFirst());

    // %f converts local file:// URI to local path and keeps non-local URIs intact
    const ResolvedLaunchCommand localPathCmd = FileManagerLaunchHelper::buildCommandFromExecLine(
        QStringLiteral("pcmanfm-qt %f"),
        {QStringLiteral("file:///tmp/my%20folder"), QStringLiteral("smb://nas/share")},
        QStringLiteral("pcmanfm-qt.desktop"),
        true);
    CHECK(localPathCmd.arguments == QStringList({
        QStringLiteral("--new-window"),
        QStringLiteral("/tmp/my folder"),
        QStringLiteral("smb://nas/share"),
    }));

    // Unknown file manager leaves hasNewWindowFlag=false so launcher can check actions / fallback
    const ResolvedLaunchCommand unknownFm = FileManagerLaunchHelper::buildCommandFromExecLine(
        QStringLiteral("thunar %F"),
        {QStringLiteral("file:///tmp/dir")},
        QStringLiteral("thunar.desktop"),
        true);
    CHECK(unknownFm.isValid());
    CHECK(!unknownFm.insertedNewWindowFlag);
    CHECK(!unknownFm.hasNewWindowFlag);
    CHECK(unknownFm.arguments == QStringList({QStringLiteral("/tmp/dir")}));

    // Flags appearing after "--" do not fool duplicate detection
    const ResolvedLaunchCommand afterDashDash = FileManagerLaunchHelper::buildCustomCommand(
        QStringLiteral("dolphin -- --new-window"),
        singleUri,
        true);
    CHECK(afterDashDash.insertedNewWindowFlag);
    CHECK(afterDashDash.arguments.first() == QLatin1String("--new-window"));

    // Custom command with explicit %u expands in-place and respects literal %%
    const ResolvedLaunchCommand customField = FileManagerLaunchHelper::buildCustomCommand(
        QStringLiteral("dolphin --title 100%% %u"),
        singleUri,
        true);
    CHECK(customField.arguments == QStringList({
        QStringLiteral("--new-window"),
        QStringLiteral("--title"),
        QStringLiteral("100%"),
        singleUri.constFirst(),
    }));
}

void testTemplateLabelUtils() {
    CHECK(TemplateLabelUtils::stripTrailingMimeDescription(QStringLiteral("Markdown.md (Markdown document)"))
          == QLatin1String("Markdown.md"));
    CHECK(TemplateLabelUtils::stripTrailingMimeDescription(QStringLiteral("Notes (Draft).docx (Microsoft Word)"))
          == QLatin1String("Notes (Draft).docx"));
    CHECK(TemplateLabelUtils::stripTrailingMimeDescription(QStringLiteral("Archive.tar.gz (Gzip archive (compressed))"))
          == QLatin1String("Archive.tar.gz"));
    CHECK(TemplateLabelUtils::stripTrailingMimeDescription(QStringLiteral("Plain Text"))
          == QLatin1String("Plain Text"));

    CHECK(TemplateLabelUtils::stripFileExtension(QStringLiteral("Markdown.md")) == QLatin1String("Markdown"));
    CHECK(TemplateLabelUtils::stripFileExtension(QStringLiteral("WPS PowerPoint.pptx")) == QLatin1String("WPS PowerPoint"));
    CHECK(TemplateLabelUtils::stripFileExtension(QStringLiteral("Backup.tar.gz")) == QLatin1String("Backup"));
    CHECK(TemplateLabelUtils::stripFileExtension(QStringLiteral(".bashrc")) == QLatin1String(".bashrc"));
    CHECK(TemplateLabelUtils::stripFileExtension(QStringLiteral("v1.0 Notes")) == QLatin1String("v1.0 Notes"));
    CHECK(TemplateLabelUtils::stripFileExtension(QStringLiteral("Plain Text")) == QLatin1String("Plain Text"));

    const QStringList rawMenu = {
        QStringLiteral("Markdown.md (Markdown document)"),
        QStringLiteral("WPS Excel.xlsx (Microsoft Excel 工作表)"),
        QStringLiteral("WPS PowerPoint.pptx (Microsoft Powerpoint)"),
        QStringLiteral("WPS Word.docx (Microsoft Word)"),
    };
    const QStringList formatted = TemplateLabelUtils::formatMenuLabels(rawMenu);
    CHECK(formatted == QStringList({
        QStringLiteral("Markdown"),
        QStringLiteral("WPS Excel"),
        QStringLiteral("WPS PowerPoint"),
        QStringLiteral("WPS Word"),
    }));

    // Colliding stems keep their file extension while still dropping the MIME description.
    const QStringList colliding = {
        QStringLiteral("Report.doc (Microsoft Word 97)"),
        QStringLiteral("Report.docx (Microsoft Word)"),
        QStringLiteral("Notes.md (Markdown document)"),
    };
    CHECK(TemplateLabelUtils::formatMenuLabels(colliding) == QStringList({
        QStringLiteral("Report.doc"),
        QStringLiteral("Report.docx"),
        QStringLiteral("Notes"),
    }));

    // Known display names protect parenthetical names that have no MIME suffix.
    const QHash<QString, QString> known = {
        {QStringLiteral("Report (2026)"), QStringLiteral("Report (2026)")},
    };
    CHECK(TemplateLabelUtils::formatMenuLabels({QStringLiteral("Report (2026)")}, known)
          == QStringList({QStringLiteral("Report (2026)")}));
}

} // namespace

int main() {
    testDropActionNegotiation();
    testPolicyStringRoundTrip();
    testMultiScreenVisibility();
    testUniqueFolderName();
    testColorTagHelpers();
    testSharedTagEdits();
    testNativeXattrRoundTrip();
    testFileManagerLaunchHelper();
    testTemplateLabelUtils();

    if(g_failures > 0) {
        std::cerr << g_failures << " test failure(s)\n";
        return EXIT_FAILURE;
    }
    std::cout << "All Phase 5 tests passed.\n";
    return EXIT_SUCCESS;
}
