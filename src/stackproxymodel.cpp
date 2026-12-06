/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "stackproxymodel.h"

#include <QImage>
#include <QPixmap>

#include <algorithm>
#include <vector>

#include <libfm-qt6/core/fileinfo.h>
#include <libfm-qt6/core/mimetype.h>
#include <libfm-qt6/foldermodel.h>

namespace NoctaliaDesktop {

namespace {
constexpr int kMaxStackPreviewIcons = 3;
} // namespace

DesktopStackProxyModel::DesktopStackProxyModel(QObject* parent)
    : Fm::ProxyFolderModel(parent),
      specialClassifier_(),
      visibilityFilter_(),
      stacksEnabled_(false),
      groupBy_(StackGroupBy::Kind),
      rebuilding_(false),
      plan_(),
      expandedKeys_(),
      collapsedRepToKey_(),
      hiddenMemberFiles_(),
      sourceRowByFile_() {
    connect(this, &Fm::ProxyFolderModel::sortFilterChanged, this, &DesktopStackProxyModel::rebuildStacks);
}

DesktopStackProxyModel::~DesktopStackProxyModel() {
    disconnectSourceModel(sourceModel());
}

void DesktopStackProxyModel::connectSourceModel(QAbstractItemModel* model) {
    if(!model) {
        return;
    }
    connect(model, &QAbstractItemModel::rowsInserted, this, &DesktopStackProxyModel::rebuildStacks);
    connect(model, &QAbstractItemModel::rowsRemoved, this, &DesktopStackProxyModel::rebuildStacks);
    connect(model, &QAbstractItemModel::modelReset, this, &DesktopStackProxyModel::rebuildStacks);
    connect(model, &QAbstractItemModel::layoutChanged, this, &DesktopStackProxyModel::rebuildStacks);
    connect(model, &QAbstractItemModel::dataChanged, this, &DesktopStackProxyModel::onSourceDataChanged);

    if(auto* fm = qobject_cast<Fm::FolderModel*>(model)) {
        connect(fm, &Fm::FolderModel::thumbnailLoaded, this, &DesktopStackProxyModel::onSourceThumbnailLoaded);
    }
}

void DesktopStackProxyModel::disconnectSourceModel(QAbstractItemModel* model) {
    if(!model) {
        return;
    }
    disconnect(model, nullptr, this, nullptr);
}

void DesktopStackProxyModel::setSourceModel(QAbstractItemModel* model) {
    disconnectSourceModel(sourceModel());
    Fm::ProxyFolderModel::setSourceModel(model);
    connectSourceModel(model);
    rebuildStacks();
}

void DesktopStackProxyModel::sort(int column, Qt::SortOrder order) {
    Fm::ProxyFolderModel::sort(column, order);
    rebuildStacks();
}

void DesktopStackProxyModel::setSpecialClassifier(SpecialClassifier classifier) {
    specialClassifier_ = std::move(classifier);
    if(stacksEnabled_) {
        rebuildStacks();
    }
}

void DesktopStackProxyModel::setVisibilityFilter(VisibilityFilter filter) {
    visibilityFilter_ = std::move(filter);
    refreshVisibilityFilter();
}

void DesktopStackProxyModel::refreshVisibilityFilter() {
    rebuildStacks();
}

void DesktopStackProxyModel::setStacksEnabled(bool enabled) {
    if(stacksEnabled_ == enabled) {
        return;
    }
    stacksEnabled_ = enabled;
    if(!stacksEnabled_) {
        expandedKeys_.clear();
    }
    rebuildStacks();
}

void DesktopStackProxyModel::setGroupBy(StackGroupBy mode) {
    if(groupBy_ == mode) {
        return;
    }
    groupBy_ = mode;
    expandedKeys_.clear();
    if(stacksEnabled_) {
        rebuildStacks();
    }
}

bool DesktopStackProxyModel::hasCollapsedStacks() const {
    return !collapsedRepToKey_.isEmpty();
}

bool DesktopStackProxyModel::isStackExpanded(const QString& stackKey) const {
    return stacksEnabled_ && expandedKeys_.contains(stackKey);
}

void DesktopStackProxyModel::setStackExpanded(const QString& stackKey, bool expanded) {
    if(!stacksEnabled_ || stackKey.isEmpty() || !plan_.groupIndexByKey.contains(stackKey)) {
        return;
    }
    const bool currentlyExpanded = expandedKeys_.contains(stackKey);
    if(currentlyExpanded == expanded) {
        return;
    }
    if(expanded) {
        expandedKeys_.insert(stackKey);
    }
    else {
        expandedKeys_.remove(stackKey);
    }
    rebuildStacks();
}

void DesktopStackProxyModel::toggleStackExpanded(const QString& stackKey) {
    setStackExpanded(stackKey, !isStackExpanded(stackKey));
}

void DesktopStackProxyModel::expandAllStacks() {
    if(!stacksEnabled_ || plan_.groups.isEmpty()) {
        return;
    }
    bool changed = false;
    for(const StackGroup& g : std::as_const(plan_.groups)) {
        if(!expandedKeys_.contains(g.key)) {
            expandedKeys_.insert(g.key);
            changed = true;
        }
    }
    if(changed) {
        rebuildStacks();
    }
}

void DesktopStackProxyModel::collapseAllStacks() {
    if(expandedKeys_.isEmpty()) {
        return;
    }
    expandedKeys_.clear();
    if(stacksEnabled_) {
        rebuildStacks();
    }
}

std::optional<StackGroup> DesktopStackProxyModel::groupForKey(const QString& stackKey) const {
    const auto it = plan_.groupIndexByKey.constFind(stackKey);
    if(it != plan_.groupIndexByKey.cend() && it.value() >= 0 && it.value() < plan_.groups.size()) {
        return plan_.groups.at(it.value());
    }
    return std::nullopt;
}

std::optional<StackGroup> DesktopStackProxyModel::groupForIndex(const QModelIndex& proxyIndex) const {
    if(!stacksEnabled_ || !proxyIndex.isValid()) {
        return std::nullopt;
    }
    const auto info = fileInfoFromIndex(proxyIndex);
    if(!info) {
        return std::nullopt;
    }
    const QString key = plan_.fileToGroupKey.value(QString::fromStdString(info->name()));
    if(key.isEmpty()) {
        return std::nullopt;
    }
    return groupForKey(key);
}

bool DesktopStackProxyModel::isCollapsedStackIndex(const QModelIndex& proxyIndex) const {
    if(!stacksEnabled_ || !proxyIndex.isValid()) {
        return false;
    }
    const auto info = fileInfoFromIndex(proxyIndex);
    if(!info) {
        return false;
    }
    return collapsedRepToKey_.contains(QString::fromStdString(info->name()));
}

bool DesktopStackProxyModel::isCollapsedStackFile(const std::string& fileName, QString* outKey) const {
    if(!stacksEnabled_) {
        return false;
    }
    const auto it = collapsedRepToKey_.constFind(QString::fromStdString(fileName));
    if(it != collapsedRepToKey_.cend()) {
        if(outKey) {
            *outKey = it.value();
        }
        return true;
    }
    return false;
}

QString DesktopStackProxyModel::stackKeyForFile(const std::string& fileName) const {
    if(!stacksEnabled_) {
        return QString();
    }
    return plan_.fileToGroupKey.value(QString::fromStdString(fileName));
}

void DesktopStackProxyModel::onSourceDataChanged(
    const QModelIndex& topLeft,
    const QModelIndex& bottomRight,
    const QList<int>& roles) {
    if(!stacksEnabled_ || rebuilding_) {
        return;
    }
    // Pure thumbnail/icon updates only require repainting the collapsed cover card.
    if(!roles.isEmpty() && roles.size() == 1 && roles.constFirst() == Qt::DecorationRole) {
        auto* fm = qobject_cast<Fm::FolderModel*>(sourceModel());
        if(!fm || !topLeft.isValid() || !bottomRight.isValid()) {
            return;
        }
        for(int r = topLeft.row(); r <= bottomRight.row(); ++r) {
            onSourceThumbnailLoaded(fm->index(r, 0), thumbnailSize());
        }
        return;
    }
    rebuildStacks();
}

void DesktopStackProxyModel::onSourceThumbnailLoaded(const QModelIndex& srcIndex, int /*size*/) {
    if(!stacksEnabled_ || rebuilding_ || !srcIndex.isValid()) {
        return;
    }
    auto* fm = qobject_cast<Fm::FolderModel*>(sourceModel());
    if(!fm) {
        return;
    }
    const auto info = fm->fileInfoFromIndex(srcIndex);
    if(!info) {
        return;
    }
    const QString key = plan_.fileToGroupKey.value(QString::fromStdString(info->name()));
    if(key.isEmpty() || expandedKeys_.contains(key)) {
        return;
    }
    const auto group = groupForKey(key);
    if(!group.has_value()) {
        return;
    }
    const QString repFile = QString::fromStdString(group->representativeFile);
    const auto rowIt = sourceRowByFile_.constFind(repFile);
    if(rowIt == sourceRowByFile_.cend()) {
        return;
    }
    const QModelIndex repProxy = mapFromSource(fm->index(rowIt.value(), 0));
    if(repProxy.isValid()) {
        Q_EMIT dataChanged(repProxy, repProxy, {Qt::DecorationRole, StackPreviewIconsRole});
    }
}

void DesktopStackProxyModel::rebuildStacks() {
    if(rebuilding_) {
        return;
    }
    rebuilding_ = true;

    const bool hadState = !plan_.groups.isEmpty() || !hiddenMemberFiles_.isEmpty() || !collapsedRepToKey_.isEmpty();
    const QHash<QString, QString> prevReps = collapsedRepToKey_;

#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
#endif
    plan_ = StackPlan{};
    collapsedRepToKey_.clear();
    hiddenMemberFiles_.clear();
    sourceRowByFile_.clear();

    auto* fm = qobject_cast<Fm::FolderModel*>(sourceModel());
    if(stacksEnabled_ && fm) {
        const int srcCount = fm->rowCount();
        struct SourceRowEntry {
            int row = -1;
            QModelIndex srcIdx;
            std::shared_ptr<const Fm::FileInfo> info;
        };
        std::vector<SourceRowEntry> visibleRows;
        visibleRows.reserve(static_cast<size_t>(srcCount));

        for(int r = 0; r < srcCount; ++r) {
            if(!Fm::ProxyFolderModel::filterAcceptsRow(r, QModelIndex())) {
                continue;
            }
            const QModelIndex idx = fm->index(r, 0);
            auto info = fm->fileInfoFromIndex(idx);
            if(!info) {
                continue;
            }
            if(visibilityFilter_ && !visibilityFilter_(info)) {
                continue;
            }
            sourceRowByFile_.insert(QString::fromStdString(info->name()), r);
            visibleRows.push_back(SourceRowEntry{r, idx, std::move(info)});
        }

        const int activeCol = std::max(0, sortColumn());
        const bool descending = (sortOrder() == Qt::DescendingOrder);
        std::stable_sort(visibleRows.begin(), visibleRows.end(), [&](const SourceRowEntry& a, const SourceRowEntry& b) {
            const QModelIndex la = fm->index(a.row, activeCol);
            const QModelIndex lb = fm->index(b.row, activeCol);
            return descending ? lessThan(lb, la) : lessThan(la, lb);
        });

        QVector<StackItemInput> inputs;
        inputs.reserve(static_cast<qsizetype>(visibleRows.size()));
        for(const SourceRowEntry& entry : visibleRows) {
            const auto& info = entry.info;
            StackItemInput in;
            in.fileName = info->name();
            in.displayName = info->displayName();
            if(const auto& mt = info->mimeType(); mt && mt->name()) {
                in.mimeType = QString::fromUtf8(mt->name());
            }
            in.mtimeEpochSec = info->mtime();
            in.crtimeEpochSec = info->crtime();
            in.isDir = info->isDir();
            in.isDesktopEntry = info->isDesktopEntry();

            if(specialClassifier_) {
                const ItemSpecialFlags flags = specialClassifier_(info);
                in.isManagedShortcut = flags.isManagedShortcut;
                in.isVolume = flags.isVolume;
            }
            if(groupBy_ == StackGroupBy::Tags && !in.isDir && !in.isManagedShortcut && !in.isVolume && info->isNative()) {
                if(const auto local = info->path().localPath()) {
                    in.tagsRaw = StackClassifier::readNativeXdgTags(QString::fromUtf8(local.get()));
                }
            }
            inputs.push_back(std::move(in));
        }

        plan_ = StackClassifier::buildStacks(inputs, groupBy_);

        // Drop expanded keys that no longer form a multi-item stack.
        for(auto it = expandedKeys_.begin(); it != expandedKeys_.end();) {
            if(!plan_.groupIndexByKey.contains(*it)) {
                it = expandedKeys_.erase(it);
            }
            else {
                ++it;
            }
        }

        for(const StackGroup& g : std::as_const(plan_.groups)) {
            if(expandedKeys_.contains(g.key)) {
                continue;
            }
            collapsedRepToKey_.insert(QString::fromStdString(g.representativeFile), g.key);
            for(int i = 1; i < g.members.size(); ++i) {
                hiddenMemberFiles_.insert(QString::fromStdString(g.members.at(i)));
            }
            // Warm up thumbnails for the top peeking cards in collapsed stacks.
            if(showThumbnails() && thumbnailSize() > 0) {
                const int previewLimit = std::min<int>(kMaxStackPreviewIcons, static_cast<int>(g.members.size()));
                for(int i = 1; i < previewLimit; ++i) {
                    const auto rIt = sourceRowByFile_.constFind(QString::fromStdString(g.members.at(i)));
                    if(rIt != sourceRowByFile_.cend()) {
                        (void)fm->thumbnailFromIndex(fm->index(rIt.value(), 0), thumbnailSize());
                    }
                }
            }
        }
    }

#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    invalidateFilter();
#endif

    if(fm && (hadState || !collapsedRepToKey_.isEmpty())) {
        emitDataChangedForRepresentatives();
        // Also refresh rows that just transitioned out of collapsed-representative mode.
        for(auto it = prevReps.constBegin(); it != prevReps.constEnd(); ++it) {
            if(collapsedRepToKey_.contains(it.key())) {
                continue;
            }
            const auto rIt = sourceRowByFile_.constFind(it.key());
            if(rIt != sourceRowByFile_.cend()) {
                const QModelIndex pIdx = mapFromSource(fm->index(rIt.value(), 0));
                if(pIdx.isValid()) {
                    Q_EMIT dataChanged(
                        pIdx,
                        pIdx,
                        {Qt::DisplayRole, Qt::ToolTipRole, StackIsCollapsedRole, StackKeyRole,
                         StackTitleRole, StackCountRole, StackIsExpandedRole, StackPreviewIconsRole});
                }
            }
        }
    }

    rebuilding_ = false;
    if(hadState || stacksEnabled_) {
        Q_EMIT stacksChanged();
    }
}

void DesktopStackProxyModel::emitDataChangedForRepresentatives() {
    auto* fm = qobject_cast<Fm::FolderModel*>(sourceModel());
    if(!fm) {
        return;
    }
    for(auto it = collapsedRepToKey_.constBegin(); it != collapsedRepToKey_.constEnd(); ++it) {
        const auto rIt = sourceRowByFile_.constFind(it.key());
        if(rIt == sourceRowByFile_.cend()) {
            continue;
        }
        const QModelIndex pIdx = mapFromSource(fm->index(rIt.value(), 0));
        if(pIdx.isValid()) {
            Q_EMIT dataChanged(
                pIdx,
                pIdx,
                {Qt::DisplayRole, Qt::ToolTipRole, Qt::DecorationRole, StackIsCollapsedRole,
                 StackKeyRole, StackTitleRole, StackCountRole, StackIsExpandedRole, StackPreviewIconsRole});
        }
    }
}

bool DesktopStackProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const {
    if(!Fm::ProxyFolderModel::filterAcceptsRow(sourceRow, sourceParent)) {
        return false;
    }
    const bool checkStacks = stacksEnabled_ && !hiddenMemberFiles_.isEmpty();
    if(!visibilityFilter_ && !checkStacks) {
        return true;
    }
    auto* fm = qobject_cast<Fm::FolderModel*>(sourceModel());
    if(!fm) {
        return true;
    }
    const auto info = fm->fileInfoFromIndex(fm->index(sourceRow, 0, sourceParent));
    if(!info) {
        return true;
    }
    if(visibilityFilter_ && !visibilityFilter_(info)) {
        return false;
    }
    if(checkStacks && hiddenMemberFiles_.contains(QString::fromStdString(info->name()))) {
        return false;
    }
    return true;
}

QIcon DesktopStackProxyModel::previewIconForSourceRow(int sourceRow) const {
    auto* fm = qobject_cast<Fm::FolderModel*>(sourceModel());
    if(!fm || sourceRow < 0 || sourceRow >= fm->rowCount()) {
        return QIcon();
    }
    const QModelIndex srcIdx = fm->index(sourceRow, 0);
    auto* mutableSelf = const_cast<DesktopStackProxyModel*>(this);
    if(mutableSelf->showThumbnails() && mutableSelf->thumbnailSize() > 0) {
        const QImage thumb = fm->thumbnailFromIndex(srcIdx, mutableSelf->thumbnailSize());
        if(!thumb.isNull()) {
            return QIcon(QPixmap::fromImage(thumb));
        }
    }
    return fm->data(srcIdx, Qt::DecorationRole).value<QIcon>();
}

QVariant DesktopStackProxyModel::data(const QModelIndex& index, int role) const {
    if(stacksEnabled_ && index.isValid() && index.column() == Fm::FolderModel::ColumnFileName) {
        const auto info = fileInfoFromIndex(index);
        if(info) {
            const QString qName = QString::fromStdString(info->name());
            const auto repIt = collapsedRepToKey_.constFind(qName);
            const bool isCollapsedRep = (repIt != collapsedRepToKey_.cend());

            switch(role) {
            case StackIsCollapsedRole:
                return isCollapsedRep;
            case StackKeyRole:
                return plan_.fileToGroupKey.value(qName);
            case StackTitleRole: {
                const QString key = plan_.fileToGroupKey.value(qName);
                const auto grp = groupForKey(key);
                return grp.has_value() ? grp->title : QString();
            }
            case StackCountRole: {
                const QString key = plan_.fileToGroupKey.value(qName);
                const auto grp = groupForKey(key);
                return grp.has_value() ? static_cast<int>(grp->members.size()) : 0;
            }
            case StackIsExpandedRole: {
                const QString key = plan_.fileToGroupKey.value(qName);
                return !key.isEmpty() && expandedKeys_.contains(key);
            }
            case StackPreviewIconsRole: {
                if(!isCollapsedRep) {
                    return QVariantList{};
                }
                const auto grp = groupForKey(repIt.value());
                if(!grp.has_value()) {
                    return QVariantList{};
                }
                QVariantList icons;
                const int limit = std::min<int>(kMaxStackPreviewIcons, static_cast<int>(grp->members.size()));
                icons.reserve(limit);
                for(int i = 0; i < limit; ++i) {
                    const auto rIt = sourceRowByFile_.constFind(QString::fromStdString(grp->members.at(i)));
                    if(rIt != sourceRowByFile_.cend()) {
                        icons.append(QVariant::fromValue(previewIconForSourceRow(rIt.value())));
                    }
                }
                return icons;
            }
            case Qt::DisplayRole:
                if(isCollapsedRep) {
                    if(const auto grp = groupForKey(repIt.value()); grp.has_value()) {
                        return grp->title;
                    }
                }
                break;
            case Qt::ToolTipRole:
                if(isCollapsedRep) {
                    if(const auto grp = groupForKey(repIt.value()); grp.has_value()) {
                        return tr("%1 (%n items)", nullptr, static_cast<int>(grp->members.size()))
                            .arg(grp->title);
                    }
                }
                break;
            default:
                break;
            }
        }
    }
    return Fm::ProxyFolderModel::data(index, role);
}

} // namespace NoctaliaDesktop
