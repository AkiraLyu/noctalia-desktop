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
#include <QSet>

#include <cerrno>
#include <cstring>

#ifdef __linux__
#include <sys/xattr.h>
#endif

namespace NoctaliaDesktop {

namespace {

bool matchesColorAlias(const QString& lowered, const QString& canonicalLower, const QString& zhAlias) {
    return lowered == canonicalLower || lowered == zhAlias;
}

} // namespace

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

QStringList FileTagUtils::readNativeTags(const QString& localFilePath) {
#ifdef __linux__
    if(localFilePath.isEmpty()) {
        return {};
    }
    const QByteArray pathBytes = localFilePath.toUtf8();
    const ssize_t size = ::getxattr(pathBytes.constData(), "user.xdg.tags", nullptr, 0);
    if(size <= 0 || size > 16384) {
        return {};
    }
    QByteArray buf(static_cast<qsizetype>(size), '\0');
    const ssize_t actual = ::getxattr(
        pathBytes.constData(),
        "user.xdg.tags",
        buf.data(),
        static_cast<size_t>(size));
    if(actual <= 0) {
        return {};
    }
    buf.truncate(static_cast<qsizetype>(actual));
    return parseTags(QString::fromUtf8(buf));
#else
    Q_UNUSED(localFilePath);
    return {};
#endif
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

} // namespace NoctaliaDesktop
