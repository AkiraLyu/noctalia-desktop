/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_DESKTOPWINDOW_H
#define NOCTALIA_DESKTOP_DESKTOPWINDOW_H

#include "desktopview.h"
#include "launcher.h"
#include "layoutengine.h"
#include "thememanager.h"
#include "volumesource.h"

#include <QColor>
#include <QHash>
#include <QPersistentModelIndex>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

#include <gio/gio.h>
#include <libfm-qt6/core/folder.h>

class QMenu;
class QScreen;
class QShortcut;
class QTimer;

namespace Fm {
class FolderModel;
class FolderViewListView;
class ProxyFolderModel;
} // namespace Fm

namespace NoctaliaDesktop {

class DesktopItemDelegate;
class QuickLookDialog;
class Settings;

class DesktopWindow : public DesktopView {
    Q_OBJECT
public:
    explicit DesktopWindow(int screenIndex, const QString& screenName = QString());
    ~DesktopWindow() override;

    void setForeground(const QColor& color);
    void setShadow(const QColor& color);
    void applyTheme(const DesktopTheme& theme);
    void setDesktopFolder();
    void updateFromSettings(Settings& settings, bool allowShortcutRemoval = false);

    void queueRelayout(int delayMs = 0);
    void saveItemPositions();
    void cleanUpIcons();

    void setItemsHidden(bool hidden);
    void toggleItemsHidden();
    bool itemsHidden() const { return desktopHideItems_; }

    // Extension seam for runtime reserved areas (e.g. Noctalia desktop widgets).
    void setExclusionRects(const QVector<QRect>& rects);
    void refreshNoctaliaWidgets();

    int screenIndex() const { return screenIndex_; }
    QString screenName() const { return screenName_; }
    QScreen* getDesktopScreen() const;

protected:
    void prepareFolderMenu(Fm::FolderMenu* menu) override;
    void prepareFileMenu(Fm::FileMenu* menu) override;
    void resizeEvent(QResizeEvent* event) override;
    void onFileClicked(int type, const std::shared_ptr<const Fm::FileInfo>& fileInfo) override;

    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

    void childDragMoveEvent(QDragMoveEvent* e) override;
    void childDropEvent(QDropEvent* e) override;
    void closeEvent(QCloseEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;

protected Q_SLOTS:
    void onDesktopPreferences();
    void onCreatingShortcut();
    void selectAll();
    void invertSelection();
    void onOpenActivated();
    void onQuickLookActivated();

    void onRowsAboutToBeRemoved(const QModelIndex& parent, int start, int end);
    void onRowsInserted(const QModelIndex& parent, int start, int end);
    void onLayoutChanged();
    void onModelSortFilterChanged();
    void onFolderStartLoading();
    void onFolderFinishLoading();
    void onFilesAdded(const Fm::FileInfoList files);

    void relayoutItems();
    void onStickToCurrentPos(bool toggled);

    void onCutActivated();
    void onCopyActivated();
    void onCopyFullPathActivated();
    void onPasteActivated();
    void onRenameActivated();
    void onDeleteActivated();
    void onFilePropertiesActivated();

    void updateTrashIcon();
    void onInlineRenaming(const QString& oldName, const QString& newName);
    void onDecidingDrop(bool accepted);
    void onDesktopSelectionChanged();
    void triggerPendingLabelRename();

private:
    void installDesktopDelegate();
    void syncDelegateItemSize();
    void cancelPendingLabelRename();
    QString positionsConfigFilePath() const;
    void loadItemPositions();
    void retrieveCustomPos();
    void storeCustomPos(bool scheduleSave = true);

    void removeBottomGap();
    QRect getWorkArea(QScreen* screen) const;
    LayoutConfig buildLayoutConfig(QScreen* screen) const;
    void addDesktopActions(QMenu* menu);
    void paintDropIndicator();

    void initShortcuts();
    void applyShortcuts();

    void updateShortcutsFromSettings(const Settings& settings, bool allowShortcutRemoval);
    void createLinkShortcut(
        const char* fileName,
        const QString& displayName,
        const QString& url,
        const char* iconName,
        const char* marker);
    void createTrashShortcut(int items);
    void createHomeShortcut();
    void createComputerShortcut();
    void createNetworkShortcut();

    void createTrashMonitor();
    void destroyTrashMonitor();
    static void onTrashChanged(
        GFileMonitor* monitor,
        GFile* gf,
        GFile* other,
        GFileMonitorEvent evt,
        DesktopWindow* pThis);
    void trustOurDesktopShortcut(const std::shared_ptr<const Fm::FileInfo>& file) const;
    bool isManagedShortcut(const std::shared_ptr<const Fm::FileInfo>& file, QString* outMarker = nullptr) const;
    bool isTrashCan(const std::shared_ptr<const Fm::FileInfo>& file) const;
    std::optional<MountedVolumeInfo> volumeForFile(const std::shared_ptr<const Fm::FileInfo>& file) const;
    void showVolumeProperties(const MountedVolumeInfo& vol, const std::shared_ptr<const Fm::FileInfo>& fallbackFile);
    void handleDropOntoVolume(const MountedVolumeInfo& vol, const Fm::FilePathList& paths, Qt::KeyboardModifiers modifiers);

    QModelIndex navigateWithKey(int key, Qt::KeyboardModifiers modifiers, const QModelIndex& start = QModelIndex());
    QModelIndex indexForPos(bool* isTrash, const QPoint& pos, const LayoutConfig& layoutCfg) const;

    void syncInputRegion(bool force = false);
    void enforceTransparency();

    Fm::ProxyFolderModel* proxyModel_;
    Fm::FolderModel* model_;
    std::shared_ptr<Fm::Folder> folder_;
    Fm::FolderViewListView* listView_;
    DesktopItemDelegate* delegate_;
    QPointer<QuickLookDialog> quickLookDialog_;
    QHash<QString, QShortcut*> actionShortcuts_;

    QColor fgColor_;
    QColor shadowColor_;
    ExternalLauncher fileLauncher_;
    bool desktopHideItems_;
    bool applyingTransparency_;

    int screenIndex_;
    QString screenName_;
    QString loadedDesktopDir_;
    QVector<QRect> exclusionRects_;
    QVector<QRect> inputHoleRects_;
    QVector<QRect> lastAppliedInputHoles_;
    QSize lastAppliedInputSize_;
    bool hasAppliedInputRegion_;

    std::unordered_map<std::string, QPoint> customItemPos_;
    std::unordered_map<std::string, QPoint> customPosStorage_;
    bool positionsDirty_;

    QTimer* relayoutTimer_;
    QTimer* selectionTimer_;
    QTimer* positionSaveTimer_;
    QTimer* trashUpdateTimer_;
    QTimer* labelRenameTimer_;
    GFileMonitor* trashMonitor_;

    QPersistentModelIndex pendingRenameIndex_;
    QPoint labelPressPos_;
    QRect dropRect_;
    QStringList filesToTrust_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_DESKTOPWINDOW_H
