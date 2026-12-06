/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_STACKMODEL_H
#define NOCTALIA_DESKTOP_STACKMODEL_H

#include <QDate>
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cstdint>
#include <optional>
#include <string>

namespace NoctaliaDesktop {

enum class StackGroupBy {
    Kind,
    DateModified,
    DateCreated,
    Tags
};

enum class CleanUpCriterion {
    Name,
    Kind,
    DateModified,
    DateCreated,
    Size
};

struct StackItemInput {
    std::string fileName;
    QString displayName;
    QString mimeType;
    QString tagsRaw; // comma-separated user.xdg.tags
    std::uint64_t mtimeEpochSec = 0;
    std::uint64_t crtimeEpochSec = 0;
    bool isDir = false;
    bool isDesktopEntry = false;
    bool isManagedShortcut = false;
    bool isVolume = false;
};

struct StackBucketInfo {
    QString key;
    QString title;
    int sortRank = 0;
    bool stackable = false;
};

struct StackGroup {
    QString key;
    QString title;
    int sortRank = 0;
    std::string representativeFile; // First member in current sort order (collapsed cover)
    QVector<std::string> members;   // All member filenames in current sort order
};

struct StackPlan {
    QVector<StackGroup> groups; // Only buckets with >= 2 members
    QHash<QString, int> groupIndexByKey;
    QHash<QString, QString> fileToGroupKey; // UTF-8 filename -> stack key (for stacked items only)
};

// Pure classification & grouping engine (Qt6::Core only, unit-testable without GUI/GIO).
class StackClassifier {
public:
    static constexpr const char* kHeaderLayoutPrefix = "__noctalia_stack_hdr__:";

    static StackBucketInfo classifyItem(
        const StackItemInput& item,
        StackGroupBy mode,
        const QDate& referenceDate = QDate::currentDate());

    // Builds collapsed/expandable stack groups from items already sorted in display order.
    // Buckets containing only a single file remain standalone (matching macOS Finder behavior).
    static StackPlan buildStacks(
        const QVector<StackItemInput>& sortedItems,
        StackGroupBy mode,
        const QDate& referenceDate = QDate::currentDate());

    static QStringList parseXdgTags(const QString& rawTags);
    static QString readNativeXdgTags(const QString& localFilePath);

    static std::string headerLayoutId(const QString& stackKey);
    static bool isHeaderLayoutId(const std::string& layoutId, QString* outStackKey = nullptr);

    static QString stackGroupByToString(StackGroupBy mode);
    static StackGroupBy stackGroupByFromString(const QString& str);

    static QString cleanUpCriterionToString(CleanUpCriterion criterion);
    static std::optional<CleanUpCriterion> cleanUpCriterionFromString(const QString& str);
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_STACKMODEL_H
