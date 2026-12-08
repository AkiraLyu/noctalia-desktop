/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "phase5core.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QProcess>
#include <QSet>
#include <QUrl>

#include <cerrno>
#include <cstring>
#include <optional>
#include <utility>

#ifdef __linux__
#include <sys/xattr.h>
#endif

namespace NoctaliaDesktop {

namespace {

bool matchesColorAlias(const QString& lowered, const QString& canonicalLower, const QString& zhAlias) {
    return lowered == canonicalLower || lowered == zhAlias;
}

} // namespace

Qt::DropAction fileDropAction(
    FileDropTarget target,
    Qt::DropActions offered,
    Qt::DropAction current,
    Qt::KeyboardModifiers modifiers) {
    Qt::DropActions supported = Qt::MoveAction;
    if(target != FileDropTarget::Trash) {
        supported |= Qt::CopyAction;
    }
    if(target == FileDropTarget::Folder) {
        supported |= Qt::LinkAction;
    }

    Qt::DropAction requested = current;
    if(target == FileDropTarget::Volume) {
        requested = Qt::CopyAction;
    }
    else if(target == FileDropTarget::Trash) {
        requested = Qt::MoveAction;
    }

    const bool control = modifiers.testFlag(Qt::ControlModifier);
    const bool shift = modifiers.testFlag(Qt::ShiftModifier);
    if(control) {
        requested = shift ? Qt::LinkAction : Qt::CopyAction;
    }
    else if(shift) {
        requested = Qt::MoveAction;
    }

    const Qt::DropActions allowed = offered & supported;
    return requested != Qt::IgnoreAction && allowed.testFlag(requested) ? requested : Qt::IgnoreAction;
}

QString ScreenAssignmentResolver::policyToString(MultiScreenPolicy policy) {
    switch(policy) {
    case MultiScreenPolicy::PrimaryOnly:
        return QStringLiteral("primary-only");
    case MultiScreenPolicy::Mirror:
        return QStringLiteral("mirror");
    case MultiScreenPolicy::Independent:
    default:
        return QStringLiteral("independent");
    }
}

MultiScreenPolicy ScreenAssignmentResolver::policyFromString(const QString& str) {
    const QString lowered = str.trimmed().toLower();
    if(lowered == QLatin1String("primary-only") || lowered == QLatin1String("primary")) {
        return MultiScreenPolicy::PrimaryOnly;
    }
    if(lowered == QLatin1String("mirror") || lowered == QLatin1String("clone")
       || lowered == QLatin1String("all")) {
        return MultiScreenPolicy::Mirror;
    }
    return MultiScreenPolicy::Independent;
}

bool ScreenAssignmentResolver::isFileVisibleOnScreen(
    const QString& fileName,
    const QString& screenName,
    const QString& primaryScreenName,
    const QStringList& connectedScreens,
    MultiScreenPolicy policy,
    const QHash<QString, QString>& assignments) {

    if(policy == MultiScreenPolicy::Mirror || connectedScreens.size() <= 1 || screenName.isEmpty()) {
        return true;
    }

    const QString effectivePrimary = (!primaryScreenName.isEmpty() && connectedScreens.contains(primaryScreenName))
                                         ? primaryScreenName
                                         : connectedScreens.constFirst();

    if(policy == MultiScreenPolicy::PrimaryOnly) {
        return screenName == effectivePrimary;
    }

    // MultiScreenPolicy::Independent
    const QString owner = assignments.value(fileName).trimmed();
    if(!owner.isEmpty() && connectedScreens.contains(owner)) {
        return screenName == owner;
    }
    // Unassigned files and files belonging to a temporarily disconnected monitor surface on primary.
    return screenName == effectivePrimary;
}

QString ScreenAssignmentResolver::uniqueFolderName(
    const QString& baseName,
    const QStringList& existingNames) {
    const QString cleanedBase = baseName.trimmed().isEmpty()
                                    ? QStringLiteral("New Folder With Items")
                                    : baseName.trimmed();
    QSet<QString> existing;
    existing.reserve(existingNames.size());
    for(const QString& name : existingNames) {
        existing.insert(name);
    }
    if(!existing.contains(cleanedBase)) {
        return cleanedBase;
    }
    for(int n = 2; n < 10000; ++n) {
        const QString candidate = QStringLiteral("%1 %2").arg(cleanedBase).arg(n);
        if(!existing.contains(candidate)) {
            return candidate;
        }
    }
    return cleanedBase + QStringLiteral(" (New)");
}

const QVector<ColorTagDef>& FileTagUtils::presetColorTags() {
    static const QVector<ColorTagDef> kPresets = {
        {QStringLiteral("Red"), QCoreApplication::translate("NoctaliaDesktop::FileTagUtils", "Red"), QColor(0xff, 0x3b, 0x30)},
        {QStringLiteral("Orange"), QCoreApplication::translate("NoctaliaDesktop::FileTagUtils", "Orange"), QColor(0xff, 0x95, 0x00)},
        {QStringLiteral("Yellow"), QCoreApplication::translate("NoctaliaDesktop::FileTagUtils", "Yellow"), QColor(0xff, 0xcc, 0x00)},
        {QStringLiteral("Green"), QCoreApplication::translate("NoctaliaDesktop::FileTagUtils", "Green"), QColor(0x34, 0xc7, 0x59)},
        {QStringLiteral("Blue"), QCoreApplication::translate("NoctaliaDesktop::FileTagUtils", "Blue"), QColor(0x00, 0x7a, 0xff)},
        {QStringLiteral("Purple"), QCoreApplication::translate("NoctaliaDesktop::FileTagUtils", "Purple"), QColor(0xaf, 0x52, 0xde)},
        {QStringLiteral("Gray"), QCoreApplication::translate("NoctaliaDesktop::FileTagUtils", "Gray"), QColor(0x8e, 0x8e, 0x93)},
    };
    return kPresets;
}

bool FileTagUtils::isPresetColorTag(const QString& tagName, QString* outCanonicalId) {
    const QString lowered = tagName.trimmed().toLower();
    if(lowered.isEmpty()) {
        return false;
    }
    struct AliasEntry {
        const char* id;
        const char* lower;
        const char* alt;
    };
    static constexpr AliasEntry kAliases[] = {
        {"Red", "red", "红色"},
        {"Orange", "orange", "橙色"},
        {"Yellow", "yellow", "黄色"},
        {"Green", "green", "绿色"},
        {"Blue", "blue", "蓝色"},
        {"Purple", "purple", "紫色"},
        {"Gray", "gray", "灰色"},
    };
    if(lowered == QLatin1String("grey")) {
        if(outCanonicalId) {
            *outCanonicalId = QStringLiteral("Gray");
        }
        return true;
    }
    for(const AliasEntry& entry : kAliases) {
        if(matchesColorAlias(lowered, QLatin1String(entry.lower), QString::fromUtf8(entry.alt))) {
            if(outCanonicalId) {
                *outCanonicalId = QLatin1String(entry.id);
            }
            return true;
        }
    }
    return false;
}

QVector<ColorTagDef> FileTagUtils::extractColorTags(const QStringList& tags, int maxCount) {
    QVector<ColorTagDef> result;
    if(tags.isEmpty() || maxCount <= 0) {
        return result;
    }
    const auto& presets = presetColorTags();
    QSet<QString> seen;
    for(const QString& rawTag : tags) {
        QString canonical;
        if(!isPresetColorTag(rawTag, &canonical) || seen.contains(canonical)) {
            continue;
        }
        seen.insert(canonical);
        for(const ColorTagDef& def : presets) {
            if(def.id == canonical) {
                result.push_back(def);
                break;
            }
        }
        if(result.size() >= maxCount) {
            break;
        }
    }
    return result;
}

QStringList FileTagUtils::parseTags(const QString& rawTags) {
    QStringList out;
    if(rawTags.trimmed().isEmpty()) {
        return out;
    }
    const QStringList parts = rawTags.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for(const QString& part : parts) {
        const QString cleaned = part.trimmed();
        if(!cleaned.isEmpty() && !containsTag(out, cleaned)) {
            out.append(cleaned);
        }
    }
    return out;
}

QString FileTagUtils::joinTags(const QStringList& tags) {
    QStringList normalized;
    normalized.reserve(tags.size());
    for(const QString& tag : tags) {
        const QString cleaned = tag.trimmed();
        if(!cleaned.isEmpty() && !containsTag(normalized, cleaned)) {
            normalized.append(cleaned);
        }
    }
    return normalized.join(QLatin1Char(','));
}

bool FileTagUtils::containsTag(const QStringList& tags, const QString& tagName) {
    const QString target = tagName.trimmed();
    if(target.isEmpty()) {
        return false;
    }
    QString targetCanonical;
    const bool targetIsColor = isPresetColorTag(target, &targetCanonical);
    for(const QString& item : tags) {
        if(item.compare(target, Qt::CaseInsensitive) == 0) {
            return true;
        }
        if(targetIsColor) {
            QString itemCanonical;
            if(isPresetColorTag(item, &itemCanonical) && itemCanonical == targetCanonical) {
                return true;
            }
        }
    }
    return false;
}

QStringList FileTagUtils::setTagPresent(const QStringList& existing, const QString& tagName, bool present) {
    const QString trimmed = tagName.trimmed();
    if(trimmed.isEmpty()) {
        return existing;
    }
    QString canonical;
    const bool isColor = isPresetColorTag(trimmed, &canonical);
    const QString normalizedTarget = isColor ? canonical : trimmed;

    QStringList out;
    out.reserve(existing.size() + 1);
    bool found = false;
    for(const QString& item : existing) {
        const QString cleanItem = item.trimmed();
        if(cleanItem.isEmpty()) {
            continue;
        }
        bool matches = (cleanItem.compare(normalizedTarget, Qt::CaseInsensitive) == 0);
        if(!matches && isColor) {
            QString itemCanonical;
            matches = isPresetColorTag(cleanItem, &itemCanonical) && itemCanonical == canonical;
        }
        if(matches) {
            if(present && !found) {
                out.append(normalizedTarget);
            }
            found = true;
        }
        else {
            out.append(cleanItem);
        }
    }
    if(present && !found) {
        out.append(normalizedTarget);
    }
    return out;
}

QStringList FileTagUtils::toggleTag(const QStringList& existing, const QString& tagName) {
    return setTagPresent(existing, tagName, !containsTag(existing, tagName));
}

QStringList FileTagUtils::clearColorTags(const QStringList& existing) {
    QStringList out;
    out.reserve(existing.size());
    for(const QString& item : existing) {
        if(!isPresetColorTag(item)) {
            out.append(item.trimmed());
        }
    }
    return out;
}

QStringList FileTagUtils::applySharedTagEdit(
    const QStringList& currentTags,
    const QStringList& originalSharedTags,
    const QStringList& editedSharedTags) {
    QStringList updated = currentTags;
    // Only remove tags that the editor showed as shared when it opened.
    updated.removeIf([&](const QString& tag) {
        return containsTag(originalSharedTags, tag) && !containsTag(editedSharedTags, tag);
    });
    for(const QString& tag : editedSharedTags) {
        if(!containsTag(originalSharedTags, tag) && !containsTag(updated, tag)) {
            updated.append(tag);
        }
    }
    return updated;
}

QStringList FileTagUtils::readNativeTags(const QString& localFilePath, QString* outError) {
    if(outError) {
        outError->clear();
    }
#ifdef __linux__
    if(localFilePath.isEmpty()) {
        if(outError) {
            *outError = QCoreApplication::translate("NoctaliaDesktop::FileTagUtils", "Empty file path");
        }
        return {};
    }
    const QByteArray pathBytes = localFilePath.toUtf8();
    char buffer[16384];
    const ssize_t size = ::getxattr(pathBytes.constData(), "user.xdg.tags", buffer, sizeof(buffer));
    if(size >= 0) {
        return parseTags(QString::fromUtf8(buffer, size));
    }
    if(errno != ENODATA && outError) {
        *outError = QString::fromLocal8Bit(std::strerror(errno));
    }
#else
    Q_UNUSED(localFilePath);
    if(outError) {
        *outError = QCoreApplication::translate("NoctaliaDesktop::FileTagUtils", "Extended attributes are unsupported on this platform");
    }
#endif
    return {};
}

bool FileTagUtils::writeNativeTags(
    const QString& localFilePath,
    const QStringList& tags,
    QString* outError) {
#ifdef __linux__
    if(localFilePath.isEmpty()) {
        if(outError) {
            *outError = QCoreApplication::translate("NoctaliaDesktop::FileTagUtils", "Empty file path");
        }
        return false;
    }
    const QByteArray pathBytes = localFilePath.toUtf8();
    const QString joined = joinTags(tags);
    if(joined.isEmpty()) {
        if(::removexattr(pathBytes.constData(), "user.xdg.tags") == 0) {
            return true;
        }
        if(errno == ENODATA) {
            return true;
        }
        if(outError) {
            *outError = QString::fromLocal8Bit(std::strerror(errno));
        }
        return false;
    }
    const QByteArray valueBytes = joined.toUtf8();
    if(::setxattr(
           pathBytes.constData(),
           "user.xdg.tags",
           valueBytes.constData(),
           static_cast<size_t>(valueBytes.size()),
           0) == 0) {
        return true;
    }
    if(outError) {
        *outError = QString::fromLocal8Bit(std::strerror(errno));
    }
    return false;
#else
    Q_UNUSED(localFilePath);
    Q_UNUSED(tags);
    if(outError) {
        *outError = QCoreApplication::translate("NoctaliaDesktop::FileTagUtils", "Extended attributes are unsupported on this platform");
    }
    return false;
#endif
}

namespace {

struct NewWindowFlagSpec {
    const char* flag;
    const char* alias; // Optional short flag equivalent (e.g. "-n" or "-w")
};

std::optional<NewWindowFlagSpec> matchNewWindowSpec(
    const QString& desktopId,
    const QString& programName) {
    const QString normId = FileManagerLaunchHelper::normalizeDesktopAppId(desktopId).toLower();
    const QString base = QFileInfo(programName.trimmed()).fileName().toLower();
    const auto matches = [&](QLatin1String target) {
        return normId == target || base == target;
    };

    if(matches(QLatin1String("org.kde.dolphin")) || matches(QLatin1String("dolphin"))) {
        return NewWindowFlagSpec{"--new-window", nullptr};
    }
    if(matches(QLatin1String("pcmanfm-qt")) || matches(QLatin1String("pcmanfm"))) {
        return NewWindowFlagSpec{"--new-window", "-n"};
    }
    if(matches(QLatin1String("org.gnome.nautilus")) || matches(QLatin1String("nautilus"))) {
        return NewWindowFlagSpec{"--new-window", "-w"};
    }
    return std::nullopt;
}

bool isShellOrGenericWrapper(const QString& lowerBase) {
    return lowerBase == QLatin1String("sh")
           || lowerBase == QLatin1String("bash")
           || lowerBase == QLatin1String("zsh")
           || lowerBase == QLatin1String("dash")
           || lowerBase == QLatin1String("fish")
           || lowerBase == QLatin1String("dbus-launch");
}

// Finds the index in `parts` after which an application CLI flag (such as --new-window)
// should be injected, accounting for `env VAR=val <prog>` and `flatpak run ... <appId>`.
// Returns -1 when the command uses an opaque wrapper whose argument layout cannot be inferred.
qsizetype findExecutableTokenIndex(const QStringList& parts, QString* outEffectiveName) {
    if(parts.isEmpty()) {
        return -1;
    }
    const QString base0 = QFileInfo(parts.constFirst()).fileName().toLower();
    if(base0 == QLatin1String("env")) {
        qsizetype i = 1;
        while(i < parts.size()) {
            const QString& tok = parts.at(i);
            if(tok == QLatin1String("--")) {
                ++i;
                break;
            }
            if(tok == QLatin1String("-u") || tok == QLatin1String("-C")
               || tok == QLatin1String("--unset") || tok == QLatin1String("--chdir")) {
                i += 2;
                continue;
            }
            if(tok.startsWith(QLatin1Char('-'))) {
                ++i;
                continue;
            }
            if(tok.contains(QLatin1Char('='))) {
                ++i;
                continue;
            }
            break;
        }
        if(i >= parts.size()) {
            return -1;
        }
        const QString innerBase = QFileInfo(parts.at(i)).fileName().toLower();
        if(isShellOrGenericWrapper(innerBase) || innerBase == QLatin1String("flatpak")) {
            return -1;
        }
        if(outEffectiveName) {
            *outEffectiveName = parts.at(i);
        }
        return i;
    }
    if(base0 == QLatin1String("flatpak")) {
        if(parts.size() < 3 || parts.at(1) != QLatin1String("run")) {
            return -1;
        }
        qsizetype i = 2;
        while(i < parts.size() && parts.at(i).startsWith(QLatin1Char('-'))) {
            ++i;
        }
        if(i >= parts.size()) {
            return -1;
        }
        QString ref = parts.at(i);
        const qsizetype slash = ref.indexOf(QLatin1Char('/'));
        if(slash > 0) {
            ref = ref.left(slash);
        }
        if(outEffectiveName) {
            *outEffectiveName = ref;
        }
        return i;
    }
    if(isShellOrGenericWrapper(base0)) {
        return -1;
    }
    if(outEffectiveName) {
        *outEffectiveName = parts.constFirst();
    }
    return 0;
}

QString targetAsLocalPath(const QString& target) {
    const QUrl url(target);
    if(url.isValid() && url.isLocalFile()) {
        return url.toLocalFile();
    }
    return target;
}

bool tokenContainsTargetFieldCode(const QString& token) {
    for(qsizetype i = 0; i + 1 < token.size(); ++i) {
        if(token.at(i) != QLatin1Char('%')) {
            continue;
        }
        const QChar code = token.at(i + 1);
        if(code == QLatin1Char('%')) {
            ++i;
            continue;
        }
        if(code == QLatin1Char('u') || code == QLatin1Char('U')
           || code == QLatin1Char('f') || code == QLatin1Char('F')) {
            return true;
        }
        ++i;
    }
    return false;
}

ResolvedLaunchCommand buildCommandInternal(
    const QString& commandLine,
    const QStringList& targets,
    const QString& desktopId,
    bool preferNewWindow,
    bool expandFieldCodes,
    const QString& iconName,
    const QString& appName) {

    ResolvedLaunchCommand result;
    QStringList parts = QProcess::splitCommand(commandLine.trimmed());
    if(parts.isEmpty()) {
        return result;
    }

    QString effectiveProgram;
    const qsizetype execIdx = findExecutableTokenIndex(parts, &effectiveProgram);
    if(execIdx >= 0) {
        const auto spec = matchNewWindowSpec(desktopId, effectiveProgram);
        if(spec.has_value()) {
            const QLatin1String primaryFlag(spec->flag);
            const QLatin1String aliasFlag(spec->alias ? spec->alias : "");
            bool alreadyPresent = false;
            for(qsizetype i = execIdx + 1; i < parts.size(); ++i) {
                const QString& arg = parts.at(i);
                if(arg == QLatin1String("--")) {
                    break;
                }
                if(arg == primaryFlag || (!aliasFlag.isEmpty() && arg == aliasFlag)) {
                    alreadyPresent = true;
                    break;
                }
            }
            if(alreadyPresent) {
                result.hasNewWindowFlag = true;
            }
            else if(preferNewWindow) {
                parts.insert(execIdx + 1, QString(primaryFlag));
                result.insertedNewWindowFlag = true;
                result.hasNewWindowFlag = true;
            }
        }
    }

    result.program = parts.takeFirst();

    bool insertedTargets = false;
    if(expandFieldCodes) {
        for(const QString& tok : std::as_const(parts)) {
            if(tok == QLatin1String("%u") || tok == QLatin1String("%U")) {
                result.arguments.append(targets);
                insertedTargets = true;
                continue;
            }
            if(tok == QLatin1String("%f") || tok == QLatin1String("%F")) {
                for(const QString& t : targets) {
                    result.arguments.append(targetAsLocalPath(t));
                }
                insertedTargets = true;
                continue;
            }
            if(tok == QLatin1String("%i")) {
                if(!iconName.isEmpty()) {
                    result.arguments.append(QStringLiteral("--icon"));
                    result.arguments.append(iconName);
                }
                continue;
            }
            if(tok == QLatin1String("%c")) {
                if(!appName.isEmpty()) {
                    result.arguments.append(appName);
                }
                continue;
            }
            if(tok == QLatin1String("%k") || tok == QLatin1String("%d") || tok == QLatin1String("%D")
               || tok == QLatin1String("%n") || tok == QLatin1String("%N")
               || tok == QLatin1String("%v") || tok == QLatin1String("%m")) {
                continue;
            }
            if(!tok.contains(QLatin1Char('%'))) {
                result.arguments.append(tok);
                continue;
            }
            QString expanded;
            expanded.reserve(tok.size());
            for(qsizetype i = 0; i < tok.size(); ++i) {
                if(tok.at(i) == QLatin1Char('%') && i + 1 < tok.size()) {
                    const QChar code = tok.at(i + 1);
                    ++i;
                    if(code == QLatin1Char('%')) {
                        expanded.append(QLatin1Char('%'));
                    }
                    else if(code == QLatin1Char('u') || code == QLatin1Char('U')) {
                        if(!targets.isEmpty()) {
                            expanded.append(targets.constFirst());
                        }
                        insertedTargets = true;
                    }
                    else if(code == QLatin1Char('f') || code == QLatin1Char('F')) {
                        if(!targets.isEmpty()) {
                            expanded.append(targetAsLocalPath(targets.constFirst()));
                        }
                        insertedTargets = true;
                    }
                    else if(code == QLatin1Char('c')) {
                        expanded.append(appName);
                    }
                    else if(code == QLatin1Char('i') || code == QLatin1Char('k')
                            || code == QLatin1Char('d') || code == QLatin1Char('D')
                            || code == QLatin1Char('n') || code == QLatin1Char('N')
                            || code == QLatin1Char('v') || code == QLatin1Char('m')) {
                        // Omit desktop-entry metadata / deprecated inline field codes.
                    }
                    else {
                        expanded.append(QLatin1Char('%'));
                        expanded.append(code);
                    }
                }
                else {
                    expanded.append(tok.at(i));
                }
            }
            result.arguments.append(expanded);
        }
    }
    else {
        result.arguments = parts;
    }

    if(!insertedTargets && !targets.isEmpty()) {
        result.arguments.append(targets);
    }
    return result;
}

} // namespace

QString FileManagerLaunchHelper::normalizeDesktopAppId(const QString& desktopId) {
    QString cleaned = desktopId.trimmed();
    if(cleaned.endsWith(QLatin1String(".desktop"), Qt::CaseInsensitive)) {
        cleaned.chop(8);
    }
    return cleaned;
}

QString FileManagerLaunchHelper::inferAppIdForProgram(const QString& programOrCommand) {
    const QStringList parts = QProcess::splitCommand(programOrCommand.trimmed());
    QString effective;
    if(findExecutableTokenIndex(parts, &effective) < 0) {
        return QString();
    }
    const QString lower = QFileInfo(effective).fileName().toLower();
    if(lower == QLatin1String("dolphin") || lower == QLatin1String("org.kde.dolphin")) {
        return QStringLiteral("org.kde.dolphin");
    }
    if(lower == QLatin1String("nautilus") || lower == QLatin1String("org.gnome.nautilus")) {
        return QStringLiteral("org.gnome.Nautilus");
    }
    if(lower == QLatin1String("pcmanfm-qt")) {
        return QStringLiteral("pcmanfm-qt");
    }
    if(lower == QLatin1String("pcmanfm")) {
        return QStringLiteral("pcmanfm");
    }
    return QString();
}

QString FileManagerLaunchHelper::newWindowFlagFor(const QString& desktopId, const QString& programName) {
    const auto spec = matchNewWindowSpec(desktopId, programName);
    return spec.has_value() ? QString::fromLatin1(spec->flag) : QString();
}

bool FileManagerLaunchHelper::execLineHasTargetFieldCode(const QString& execLine) {
    const QStringList parts = QProcess::splitCommand(execLine.trimmed());
    for(qsizetype i = 1; i < parts.size(); ++i) {
        if(tokenContainsTargetFieldCode(parts.at(i))) {
            return true;
        }
    }
    return false;
}

ResolvedLaunchCommand FileManagerLaunchHelper::buildCommandFromExecLine(
    const QString& execLine,
    const QStringList& targets,
    const QString& desktopId,
    bool preferNewWindow,
    const QString& iconName,
    const QString& appName) {
    return buildCommandInternal(execLine, targets, desktopId, preferNewWindow, true, iconName, appName);
}

ResolvedLaunchCommand FileManagerLaunchHelper::buildCustomCommand(
    const QString& commandLine,
    const QStringList& targets,
    bool preferNewWindow) {
    const bool expand = execLineHasTargetFieldCode(commandLine);
    return buildCommandInternal(commandLine, targets, QString(), preferNewWindow, expand, QString(), QString());
}

namespace {

bool looksLikeFileExtension(const QString& ext) {
    if(ext.isEmpty() || ext.size() > 16) {
        return false;
    }
    for(const QChar ch : ext) {
        if(!ch.isLetterOrNumber() && ch != QLatin1Char('+') && ch != QLatin1Char('-') && ch != QLatin1Char('_')) {
            return false;
        }
    }
    return true;
}

} // namespace

QString TemplateLabelUtils::stripTrailingMimeDescription(const QString& rawLabel) {
    if(!rawLabel.endsWith(QLatin1Char(')'))) {
        return rawLabel;
    }
    int depth = 0;
    qsizetype openPos = -1;
    for(qsizetype i = rawLabel.size() - 1; i >= 0; --i) {
        const QChar ch = rawLabel.at(i);
        if(ch == QLatin1Char(')')) {
            ++depth;
        }
        else if(ch == QLatin1Char('(')) {
            --depth;
            if(depth == 0) {
                openPos = i;
                break;
            }
        }
    }
    if(openPos >= 2 && rawLabel.at(openPos - 1) == QLatin1Char(' ')) {
        const QString prefix = rawLabel.left(openPos - 1);
        if(!prefix.trimmed().isEmpty()) {
            return prefix;
        }
    }
    return rawLabel;
}

QString TemplateLabelUtils::stripFileExtension(const QString& displayName) {
    if(displayName.isEmpty()) {
        return displayName;
    }
    const QString lower = displayName.toLower();
    static constexpr const char* kCompoundExts[] = {
        ".tar.gz",
        ".tar.xz",
        ".tar.zst",
        ".tar.bz2",
        ".tar.lz",
        ".tar.lz4",
    };
    for(const char* rawExt : kCompoundExts) {
        const QLatin1String ext(rawExt);
        const qsizetype stemLen = displayName.size() - ext.size();
        if(lower.endsWith(ext) && stemLen > 0
           && !(stemLen == 1 && displayName.at(0) == QLatin1Char('.'))) {
            return displayName.left(stemLen);
        }
    }

    const qsizetype lastDot = displayName.lastIndexOf(QLatin1Char('.'));
    if(lastDot <= 0 || lastDot + 1 >= displayName.size()) {
        return displayName;
    }
    const QString ext = displayName.mid(lastDot + 1);
    if(!looksLikeFileExtension(ext)) {
        return displayName;
    }
    return displayName.left(lastDot);
}

QStringList TemplateLabelUtils::formatMenuLabels(
    const QStringList& rawLabels,
    const QHash<QString, QString>& knownDisplayNameByRaw) {
    QStringList displayNames;
    displayNames.reserve(rawLabels.size());
    QStringList stems;
    stems.reserve(rawLabels.size());
    QHash<QString, int> stemCounts;

    for(const QString& raw : rawLabels) {
        const auto knownIt = knownDisplayNameByRaw.constFind(raw);
        const QString display = (knownIt != knownDisplayNameByRaw.cend() && !knownIt.value().isEmpty())
                                    ? knownIt.value()
                                    : stripTrailingMimeDescription(raw);
        const QString stem = stripFileExtension(display);
        displayNames.append(display);
        stems.append(stem);
        stemCounts[stem.toLower()] += 1;
    }

    QStringList out;
    out.reserve(rawLabels.size());
    for(qsizetype i = 0; i < rawLabels.size(); ++i) {
        const QString& stem = stems.at(i);
        if(stemCounts.value(stem.toLower()) > 1) {
            out.append(displayNames.at(i));
        }
        else {
            out.append(stem);
        }
    }
    return out;
}

} // namespace NoctaliaDesktop
