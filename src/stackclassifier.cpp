/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "stackmodel.h"

#include <QCoreApplication>
#include <QDateTime>

#include <algorithm>
#include <string_view>

#ifdef __linux__
#include <sys/xattr.h>
#endif

namespace NoctaliaDesktop {

namespace {

QString normalizedExtension(const QString& fileName) {
    const QString lower = fileName.toLower();
    if(lower.endsWith(QLatin1String(".tar.gz"))
       || lower.endsWith(QLatin1String(".tar.xz"))
       || lower.endsWith(QLatin1String(".tar.zst"))
       || lower.endsWith(QLatin1String(".tar.bz2"))
       || lower.endsWith(QLatin1String(".tar.lz"))
       || lower.endsWith(QLatin1String(".tar.lz4"))) {
        return QStringLiteral("tar");
    }
    const qsizetype dot = lower.lastIndexOf(QLatin1Char('.'));
    if(dot <= 0 || dot + 1 >= lower.size()) {
        return QString();
    }
    return lower.mid(dot + 1);
}

bool looksLikeScreenshot(const QString& name) {
    const QString lower = name.trimmed().toLower();
    return lower.startsWith(QLatin1String("screenshot"))
           || lower.startsWith(QLatin1String("screen shot"))
           || lower.startsWith(QLatin1String("screen_shot"))
           || lower.startsWith(QLatin1String("scr_"))
           || lower.startsWith(QLatin1String("grim_"))
           || lower.startsWith(QLatin1String("grim-"))
           || lower.startsWith(QLatin1String("satty-"))
           || lower.startsWith(QLatin1String("flameshot"))
           || name.startsWith(QStringLiteral("截屏"))
           || name.startsWith(QStringLiteral("截图"));
}

StackBucketInfo classifyByKind(const StackItemInput& item) {
    const QString qName = QString::fromStdString(item.fileName);
    const QString ext = normalizedExtension(qName);
    const QString mime = item.mimeType.trimmed().toLower();

    if(item.isDesktopEntry || ext == QLatin1String("desktop") || ext == QLatin1String("appimage")
       || mime == QLatin1String("application/x-desktop")
       || mime == QLatin1String("application/vnd.appimage")) {
        return {QStringLiteral("kind:applications"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Applications"), 100, true};
    }

    if(mime.startsWith(QLatin1String("image/"))
       || ext == QLatin1String("png") || ext == QLatin1String("jpg") || ext == QLatin1String("jpeg")
       || ext == QLatin1String("webp") || ext == QLatin1String("gif") || ext == QLatin1String("svg")
       || ext == QLatin1String("bmp") || ext == QLatin1String("tif") || ext == QLatin1String("tiff")
       || ext == QLatin1String("heic") || ext == QLatin1String("heif") || ext == QLatin1String("avif")
       || ext == QLatin1String("ico") || ext == QLatin1String("jxl") || ext == QLatin1String("raw")
       || ext == QLatin1String("dng") || ext == QLatin1String("psd") || ext == QLatin1String("xcf")) {
        if(looksLikeScreenshot(qName) || looksLikeScreenshot(item.displayName)) {
            return {QStringLiteral("kind:screenshots"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Screenshots"), 15, true};
        }
        return {QStringLiteral("kind:images"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Images"), 10, true};
    }

    if(mime == QLatin1String("application/pdf") || ext == QLatin1String("pdf")) {
        return {QStringLiteral("kind:pdf"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "PDF Documents"), 20, true};
    }

    if(ext == QLatin1String("xls") || ext == QLatin1String("xlsx") || ext == QLatin1String("xlsm")
       || ext == QLatin1String("ods") || ext == QLatin1String("csv") || ext == QLatin1String("tsv")
       || ext == QLatin1String("numbers")
       || mime.contains(QLatin1String("spreadsheet"))
       || mime == QLatin1String("text/csv")
       || mime == QLatin1String("application/vnd.ms-excel")) {
        return {QStringLiteral("kind:spreadsheets"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Spreadsheets"), 40, true};
    }

    if(ext == QLatin1String("ppt") || ext == QLatin1String("pptx") || ext == QLatin1String("odp")
       || ext == QLatin1String("key")
       || mime.contains(QLatin1String("presentation"))
       || mime == QLatin1String("application/vnd.ms-powerpoint")) {
        return {QStringLiteral("kind:presentations"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Presentations"), 50, true};
    }

    if(mime.startsWith(QLatin1String("video/"))
       || ext == QLatin1String("mp4") || ext == QLatin1String("mkv") || ext == QLatin1String("mov")
       || ext == QLatin1String("avi") || ext == QLatin1String("webm") || ext == QLatin1String("m4v")
       || ext == QLatin1String("flv") || ext == QLatin1String("wmv") || ext == QLatin1String("ts")) {
        return {QStringLiteral("kind:movies"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Movies"), 60, true};
    }

    if(mime.startsWith(QLatin1String("audio/"))
       || ext == QLatin1String("mp3") || ext == QLatin1String("flac") || ext == QLatin1String("wav")
       || ext == QLatin1String("ogg") || ext == QLatin1String("opus") || ext == QLatin1String("m4a")
       || ext == QLatin1String("aac") || ext == QLatin1String("wma") || ext == QLatin1String("aiff")) {
        return {QStringLiteral("kind:audio"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Audio"), 70, true};
    }

    if(ext == QLatin1String("zip") || ext == QLatin1String("tar") || ext == QLatin1String("gz")
       || ext == QLatin1String("tgz") || ext == QLatin1String("xz") || ext == QLatin1String("zst")
       || ext == QLatin1String("bz2") || ext == QLatin1String("7z") || ext == QLatin1String("rar")
       || ext == QLatin1String("iso") || ext == QLatin1String("img") || ext == QLatin1String("dmg")
       || ext == QLatin1String("deb") || ext == QLatin1String("rpm") || ext == QLatin1String("apk")
       || mime == QLatin1String("application/zip")
       || mime == QLatin1String("application/x-tar")
       || mime == QLatin1String("application/gzip")
       || mime == QLatin1String("application/x-xz")
       || mime == QLatin1String("application/zstd")
       || mime == QLatin1String("application/x-7z-compressed")
       || mime == QLatin1String("application/vnd.rar")
       || mime == QLatin1String("application/x-bzip2")
       || mime == QLatin1String("application/x-compressed-tar")) {
        return {QStringLiteral("kind:archives"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Archives"), 80, true};
    }

    if(ext == QLatin1String("c") || ext == QLatin1String("h") || ext == QLatin1String("cc")
       || ext == QLatin1String("cpp") || ext == QLatin1String("cxx") || ext == QLatin1String("hpp")
       || ext == QLatin1String("rs") || ext == QLatin1String("py") || ext == QLatin1String("pyi")
       || ext == QLatin1String("js") || ext == QLatin1String("mjs") || ext == QLatin1String("cjs")
       || ext == QLatin1String("jsx") || ext == QLatin1String("tsx") || ext == QLatin1String("go")
       || ext == QLatin1String("java") || ext == QLatin1String("kt") || ext == QLatin1String("swift")
       || ext == QLatin1String("sh") || ext == QLatin1String("bash") || ext == QLatin1String("zsh")
       || ext == QLatin1String("fish") || ext == QLatin1String("lua") || ext == QLatin1String("rb")
       || ext == QLatin1String("php") || ext == QLatin1String("sql") || ext == QLatin1String("json")
       || ext == QLatin1String("toml") || ext == QLatin1String("yaml") || ext == QLatin1String("yml")
       || ext == QLatin1String("xml") || ext == QLatin1String("html") || ext == QLatin1String("htm")
       || ext == QLatin1String("css") || ext == QLatin1String("scss") || ext == QLatin1String("qml")
       || ext == QLatin1String("cmake") || ext == QLatin1String("nix") || ext == QLatin1String("diff")
       || ext == QLatin1String("patch")
       || mime == QLatin1String("application/json")
       || mime == QLatin1String("application/toml")
       || mime == QLatin1String("application/x-shellscript")
       || mime == QLatin1String("text/x-python")
       || mime == QLatin1String("text/x-csrc")
       || mime == QLatin1String("text/x-c++src")
       || mime == QLatin1String("text/rust")
       || mime == QLatin1String("text/javascript")
       || mime == QLatin1String("application/javascript")
       || mime == QLatin1String("text/html")
       || mime == QLatin1String("text/css")) {
        return {QStringLiteral("kind:developer"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Developer"), 90, true};
    }

    if(ext == QLatin1String("txt") || ext == QLatin1String("md") || ext == QLatin1String("markdown")
       || ext == QLatin1String("rst") || ext == QLatin1String("org") || ext == QLatin1String("rtf")
       || ext == QLatin1String("doc") || ext == QLatin1String("docx") || ext == QLatin1String("odt")
       || ext == QLatin1String("pages") || ext == QLatin1String("epub") || ext == QLatin1String("mobi")
       || ext == QLatin1String("azw3") || ext == QLatin1String("djvu") || ext == QLatin1String("tex")
       || ext == QLatin1String("log") || ext == QLatin1String("typ")
       || mime.startsWith(QLatin1String("text/"))
       || mime == QLatin1String("application/epub+zip")
       || mime == QLatin1String("application/rtf")
       || mime == QLatin1String("application/msword")
       || mime.contains(QLatin1String("wordprocessingml"))
       || mime.contains(QLatin1String("opendocument.text"))) {
        return {QStringLiteral("kind:documents"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Documents"), 30, true};
    }

    return {QStringLiteral("kind:other"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Other"), 110, true};
}

StackBucketInfo classifyByEpochDate(std::uint64_t epochSec, const QDate& referenceDate) {
    if(epochSec == 0 || !referenceDate.isValid()) {
        return {QStringLiteral("date:unknown"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Unknown Date"), 99999, true};
    }
    const QDate itemDate = QDateTime::fromSecsSinceEpoch(static_cast<qint64>(epochSec)).date();
    if(!itemDate.isValid()) {
        return {QStringLiteral("date:unknown"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Unknown Date"), 99999, true};
    }

    const qint64 daysAgo = itemDate.daysTo(referenceDate);
    if(daysAgo <= 0) {
        return {QStringLiteral("date:today"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Today"), 10, true};
    }
    if(daysAgo == 1) {
        return {QStringLiteral("date:yesterday"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Yesterday"), 20, true};
    }
    if(daysAgo <= 7) {
        return {QStringLiteral("date:prev7"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Previous 7 Days"), 30, true};
    }
    if(daysAgo <= 30) {
        return {QStringLiteral("date:prev30"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Previous 30 Days"), 40, true};
    }
    if(itemDate.year() == referenceDate.year()) {
        return {QStringLiteral("date:this-year"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "Earlier This Year"), 50, true};
    }
    const int year = itemDate.year();
    const int rank = 100 + std::max(0, referenceDate.year() - year);
    return {
        QStringLiteral("date:year:%1").arg(year),
        QString::number(year),
        rank,
        true
    };
}

} // namespace

QStringList StackClassifier::parseXdgTags(const QString& rawTags) {
    QStringList tags;
    if(rawTags.trimmed().isEmpty()) {
        return tags;
    }
    const QStringList parts = rawTags.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for(const QString& part : parts) {
        const QString cleaned = part.trimmed();
        if(!cleaned.isEmpty() && !tags.contains(cleaned, Qt::CaseInsensitive)) {
            tags.append(cleaned);
        }
    }
    return tags;
}

QString StackClassifier::readNativeXdgTags(const QString& localFilePath) {
#ifdef __linux__
    if(localFilePath.isEmpty()) {
        return QString();
    }
    const QByteArray pathBytes = localFilePath.toUtf8();
    const ssize_t size = ::getxattr(pathBytes.constData(), "user.xdg.tags", nullptr, 0);
    if(size <= 0 || size > 16384) {
        return QString();
    }
    QByteArray buf(static_cast<qsizetype>(size), '\0');
    const ssize_t actual = ::getxattr(
        pathBytes.constData(),
        "user.xdg.tags",
        buf.data(),
        static_cast<size_t>(size));
    if(actual <= 0) {
        return QString();
    }
    buf.truncate(static_cast<qsizetype>(actual));
    return QString::fromUtf8(buf);
#else
    Q_UNUSED(localFilePath);
    return QString();
#endif
}

StackBucketInfo StackClassifier::classifyItem(
    const StackItemInput& item,
    StackGroupBy mode,
    const QDate& referenceDate) {

    // Match macOS Finder Desktop Stacks: volumes, managed shortcuts, and folders remain unstacked.
    if(item.isVolume || item.isManagedShortcut || item.isDir || item.fileName.empty()) {
        return {QString(), QString(), 0, false};
    }

    switch(mode) {
    case StackGroupBy::Kind:
        return classifyByKind(item);
    case StackGroupBy::DateModified:
        return classifyByEpochDate(item.mtimeEpochSec, referenceDate);
    case StackGroupBy::DateCreated: {
        const std::uint64_t ts = (item.crtimeEpochSec > 0) ? item.crtimeEpochSec : item.mtimeEpochSec;
        return classifyByEpochDate(ts, referenceDate);
    }
    case StackGroupBy::Tags: {
        const QStringList tags = parseXdgTags(item.tagsRaw);
        if(tags.isEmpty()) {
            return {QStringLiteral("tag:__none__"), QCoreApplication::translate("NoctaliaDesktop::StackClassifier", "No Tags"), 1000, true};
        }
        const QString primary = tags.constFirst();
        return {QStringLiteral("tag:") + primary.toLower(), primary, 100, true};
    }
    }
    return {QString(), QString(), 0, false};
}

StackPlan StackClassifier::buildStacks(
    const QVector<StackItemInput>& sortedItems,
    StackGroupBy mode,
    const QDate& referenceDate) {

    StackPlan plan;
    if(sortedItems.isEmpty()) {
        return plan;
    }

    // In Tags mode, avoid collapsing the entire desktop into a single "No Tags" stack
    // when zero files carry user.xdg.tags attributes.
    bool anyTagged = false;
    if(mode == StackGroupBy::Tags) {
        for(const StackItemInput& item : sortedItems) {
            if(!item.isVolume && !item.isManagedShortcut && !item.isDir
               && !parseXdgTags(item.tagsRaw).isEmpty()) {
                anyTagged = true;
                break;
            }
        }
        if(!anyTagged) {
            return plan;
        }
    }

    QVector<StackGroup> rawGroups;
    QHash<QString, int> rawIndexByKey;

    for(const StackItemInput& item : sortedItems) {
        const StackBucketInfo bucket = classifyItem(item, mode, referenceDate);
        if(!bucket.stackable || bucket.key.isEmpty()) {
            continue;
        }
        auto it = rawIndexByKey.constFind(bucket.key);
        if(it == rawIndexByKey.cend()) {
            StackGroup group;
            group.key = bucket.key;
            group.title = bucket.title;
            group.sortRank = bucket.sortRank;
            group.representativeFile = item.fileName;
            group.members.push_back(item.fileName);
            rawIndexByKey.insert(bucket.key, static_cast<int>(rawGroups.size()));
            rawGroups.push_back(std::move(group));
        }
        else {
            rawGroups[it.value()].members.push_back(item.fileName);
        }
    }

    for(StackGroup& group : rawGroups) {
        if(group.members.size() < 2) {
            continue;
        }
        plan.groups.push_back(std::move(group));
    }

    std::stable_sort(plan.groups.begin(), plan.groups.end(), [](const StackGroup& a, const StackGroup& b) {
        if(a.sortRank != b.sortRank) {
            return a.sortRank < b.sortRank;
        }
        return QString::localeAwareCompare(a.title, b.title) < 0;
    });

    for(int i = 0; i < plan.groups.size(); ++i) {
        const StackGroup& g = plan.groups[i];
        plan.groupIndexByKey.insert(g.key, i);
        for(const std::string& file : g.members) {
            plan.fileToGroupKey.insert(QString::fromStdString(file), g.key);
        }
    }

    return plan;
}

std::string StackClassifier::headerLayoutId(const QString& stackKey) {
    return std::string(kHeaderLayoutPrefix) + stackKey.toStdString();
}

bool StackClassifier::isHeaderLayoutId(const std::string& layoutId, QString* outStackKey) {
    const std::string_view prefix(kHeaderLayoutPrefix);
    if(layoutId.size() <= prefix.size() || layoutId.compare(0, prefix.size(), prefix) != 0) {
        return false;
    }
    if(outStackKey) {
        *outStackKey = QString::fromStdString(layoutId.substr(prefix.size()));
    }
    return true;
}

QString StackClassifier::stackGroupByToString(StackGroupBy mode) {
    switch(mode) {
    case StackGroupBy::DateModified:
        return QStringLiteral("date-modified");
    case StackGroupBy::DateCreated:
        return QStringLiteral("date-created");
    case StackGroupBy::Tags:
        return QStringLiteral("tags");
    case StackGroupBy::Kind:
    default:
        return QStringLiteral("kind");
    }
}

StackGroupBy StackClassifier::stackGroupByFromString(const QString& str) {
    const QString lowered = str.trimmed().toLower();
    if(lowered == QLatin1String("date-modified") || lowered == QLatin1String("mtime")
       || lowered == QLatin1String("modified")) {
        return StackGroupBy::DateModified;
    }
    if(lowered == QLatin1String("date-created") || lowered == QLatin1String("crtime")
       || lowered == QLatin1String("created") || lowered == QLatin1String("date-added")) {
        return StackGroupBy::DateCreated;
    }
    if(lowered == QLatin1String("tags") || lowered == QLatin1String("tag")) {
        return StackGroupBy::Tags;
    }
    return StackGroupBy::Kind;
}

QString StackClassifier::cleanUpCriterionToString(CleanUpCriterion criterion) {
    switch(criterion) {
    case CleanUpCriterion::Kind:
        return QStringLiteral("kind");
    case CleanUpCriterion::DateModified:
        return QStringLiteral("date-modified");
    case CleanUpCriterion::DateCreated:
        return QStringLiteral("date-created");
    case CleanUpCriterion::Size:
        return QStringLiteral("size");
    case CleanUpCriterion::Name:
    default:
        return QStringLiteral("name");
    }
}

std::optional<CleanUpCriterion> StackClassifier::cleanUpCriterionFromString(const QString& str) {
    const QString lowered = str.trimmed().toLower();
    if(lowered == QLatin1String("name")) {
        return CleanUpCriterion::Name;
    }
    if(lowered == QLatin1String("kind") || lowered == QLatin1String("type")) {
        return CleanUpCriterion::Kind;
    }
    if(lowered == QLatin1String("date-modified") || lowered == QLatin1String("mtime")
       || lowered == QLatin1String("modified") || lowered == QLatin1String("date")) {
        return CleanUpCriterion::DateModified;
    }
    if(lowered == QLatin1String("date-created") || lowered == QLatin1String("crtime")
       || lowered == QLatin1String("created")) {
        return CleanUpCriterion::DateCreated;
    }
    if(lowered == QLatin1String("size")) {
        return CleanUpCriterion::Size;
    }
    return std::nullopt;
}

} // namespace NoctaliaDesktop
