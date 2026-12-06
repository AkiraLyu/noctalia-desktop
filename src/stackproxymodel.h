/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_STACKPROXYMODEL_H
#define NOCTALIA_DESKTOP_STACKPROXYMODEL_H

#include "stackmodel.h"

#include <QHash>
#include <QIcon>
#include <QSet>
#include <QString>
#include <QVariant>
#include <QVector>

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <libfm-qt6/proxyfoldermodel.h>

namespace Fm {
class FileInfo;
} // namespace Fm

namespace NoctaliaDesktop {

struct ItemSpecialFlags {
    bool isManagedShortcut = false;
    bool isVolume = false;
};

// ABI-safe subclass of Fm::ProxyFolderModel providing virtual macOS Desktop Stacks.
// Collapsed stacks keep their top representative row visible (decorating its roles with
// stack metadata and up to 3 preview thumbnails) while filtering sibling rows out.
// Expanded stacks expose all real rows contiguously so selection, Quick Look, DND,
// inline rename, and context menus continue working natively.
class DesktopStackProxyModel : public Fm::ProxyFolderModel {
    Q_OBJECT
public:
    enum StackRole {
        StackIsCollapsedRole = Qt::UserRole + 200,
        StackKeyRole,
        StackTitleRole,
        StackCountRole,
        StackIsExpandedRole,
        StackPreviewIconsRole
    };

    using SpecialClassifier = std::function<ItemSpecialFlags(const std::shared_ptr<const Fm::FileInfo>&)>;
    using VisibilityFilter = std::function<bool(const std::shared_ptr<const Fm::FileInfo>&)>;

    explicit DesktopStackProxyModel(QObject* parent = nullptr);
    ~DesktopStackProxyModel() override;

    void setSourceModel(QAbstractItemModel* model) override;
    void sort(int column, Qt::SortOrder order = Qt::AscendingOrder) override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;

    void setSpecialClassifier(SpecialClassifier classifier);
    void setVisibilityFilter(VisibilityFilter filter);
    void refreshVisibilityFilter();

    bool stacksEnabled() const { return stacksEnabled_; }
    void setStacksEnabled(bool enabled);

    StackGroupBy groupBy() const { return groupBy_; }
    void setGroupBy(StackGroupBy mode);

    bool hasAnyStacks() const { return !plan_.groups.isEmpty(); }
    bool hasExpandedStacks() const { return !expandedKeys_.isEmpty(); }
    bool hasCollapsedStacks() const;
    bool isStackExpanded(const QString& stackKey) const;

    void setStackExpanded(const QString& stackKey, bool expanded);
    void toggleStackExpanded(const QString& stackKey);
    void expandAllStacks();
    void collapseAllStacks();

    const StackPlan& stackPlan() const { return plan_; }
    std::optional<StackGroup> groupForKey(const QString& stackKey) const;
    std::optional<StackGroup> groupForIndex(const QModelIndex& proxyIndex) const;
    bool isCollapsedStackIndex(const QModelIndex& proxyIndex) const;
    bool isCollapsedStackFile(const std::string& fileName, QString* outKey = nullptr) const;
    QString stackKeyForFile(const std::string& fileName) const;

    void rebuildStacks();

Q_SIGNALS:
    void stacksChanged();

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;

private:
    void connectSourceModel(QAbstractItemModel* model);
    void disconnectSourceModel(QAbstractItemModel* model);
    void onSourceDataChanged(const QModelIndex& topLeft, const QModelIndex& bottomRight, const QList<int>& roles);
    void onSourceThumbnailLoaded(const QModelIndex& srcIndex, int size);
    void emitDataChangedForRepresentatives();
    QIcon previewIconForSourceRow(int sourceRow) const;

    SpecialClassifier specialClassifier_;
    VisibilityFilter visibilityFilter_;
    bool stacksEnabled_;
    StackGroupBy groupBy_;
    bool rebuilding_;

    StackPlan plan_;
    QSet<QString> expandedKeys_;
    QHash<QString, QString> collapsedRepToKey_; // UTF-8 filename -> stack key
    QSet<QString> hiddenMemberFiles_;           // UTF-8 filenames hidden inside collapsed stacks
    QHash<QString, int> sourceRowByFile_;       // UTF-8 filename -> source model row
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_STACKPROXYMODEL_H
