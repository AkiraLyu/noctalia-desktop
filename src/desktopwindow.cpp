/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "desktopwindow.h"

#include "application.h"
#include "desktopentrydialog.h"
#include "desktopitemdelegate.h"
#include "quicklookdialog.h"
#include "settings.h"
#include "shellbridge.h"
#include "surface.h"
#include "widgettracker.h"
#include "xdgdir.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QCursor>
#include <QDir>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPalette>
#include <QPointer>
#include <QProcess>
#include <QResizeEvent>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QShowEvent>
#include <QStandardPaths>
#include <QStyleOption>
#include <QTimer>
#include <QToolTip>
#include <QUrl>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <set>
#include <vector>

#include <libfm-qt6/core/fileinfo.h>
#include <libfm-qt6/core/fileinfojob.h>
#include <libfm-qt6/filemenu.h>
#include <libfm-qt6/fileoperation.h>
#include <libfm-qt6/filepropsdialog.h>
#include <libfm-qt6/folderitemdelegate.h>
#include <libfm-qt6/foldermenu.h>
#include <libfm-qt6/foldermodel.h>
#include <libfm-qt6/folderview_p.h>
#include <libfm-qt6/proxyfoldermodel.h>
#include <libfm-qt6/utilities.h>

namespace NoctaliaDesktop {

namespace {

constexpr const char* kShortcutMarkerKey = "X-Noctalia-Desktop-Shortcut";
constexpr int kPositionSaveDebounceMs = 1000;
constexpr int kTrashUpdateDebounceMs = 250;

QString readKeyFileString(const char* filePath, const char* key) {
    if(!filePath || !key) {
        return QString();
    }
    GKeyFile* kf = g_key_file_new();
    QString value;
    if(g_key_file_load_from_file(kf, filePath, G_KEY_FILE_NONE, nullptr)) {
        Fm::CStrPtr raw{g_key_file_get_string(kf, "Desktop Entry", key, nullptr)};
        if(raw) {
            value = QString::fromUtf8(raw.get());
        }
    }
    g_key_file_free(kf);
    return value;
}

bool readTrashIconIsEmpty(const std::shared_ptr<const Fm::FileInfo>& file) {
    if(!file) {
        return false;
    }
    const auto local = file->path().localPath();
    if(!local) {
        return false;
    }
    return readKeyFileString(local.get(), "Icon") == QLatin1String("user-trash");
}

QString sanitizeScreenKey(const QString& screenName, int screenIndex) {
    if(screenName.isEmpty()) {
        return QString::number(screenIndex);
    }
    QString key = screenName;
    key.replace(QLatin1Char('/'), QLatin1Char('_'));
    key.replace(QLatin1Char('\\'), QLatin1Char('_'));
    return key;
}

} // namespace

DesktopWindow::DesktopWindow(int screenIndex, const QString& screenName)
    : DesktopView(nullptr),
      proxyModel_(nullptr),
      model_(nullptr),
      folder_(),
      listView_(nullptr),
      delegate_(nullptr),
      quickLookDialog_(),
      actionShortcuts_(),
      fgColor_(Qt::white),
      shadowColor_(QColor(0, 0, 0, 180)),
      fileLauncher_(),
      desktopHideItems_(false),
      applyingTransparency_(false),
      screenIndex_(screenIndex),
      screenName_(screenName),
      loadedDesktopDir_(),
      exclusionRects_(),
      inputHoleRects_(),
      lastAppliedInputHoles_(),
      lastAppliedInputSize_(),
      hasAppliedInputRegion_(false),
      customItemPos_(),
      customPosStorage_(),
      positionsDirty_(false),
      relayoutTimer_(nullptr),
      selectionTimer_(nullptr),
      positionSaveTimer_(nullptr),
      trashUpdateTimer_(nullptr),
      labelRenameTimer_(nullptr),
      trashMonitor_(nullptr),
      pendingRenameIndex_(),
      labelPressPos_(),
      dropRect_(),
      filesToTrust_() {

    setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_DeleteOnClose, false);

    const QString titleSuffix = screenName_.isEmpty() ? QString::number(screenIndex_) : screenName_;
    setWindowTitle(QStringLiteral("noctalia-desktop-") + titleSuffix);

    DesktopView::setFileLauncher(&fileLauncher_);

    listView_ = static_cast<Fm::FolderViewListView*>(childView());
    listView_->setMovement(QListView::Snap);
    listView_->setResizeMode(QListView::Adjust);
    listView_->setFlow(QListView::TopToBottom);
    listView_->setDropIndicatorShown(false);
    listView_->setFrameShape(QFrame::NoFrame);
    listView_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    listView_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    listView_->setMouseTracking(true);
    listView_->viewport()->setMouseTracking(true);
    listView_->viewport()->setAttribute(Qt::WA_Hover, true);

    installDesktopDelegate();
    enforceTransparency();

    positionSaveTimer_ = new QTimer(this);
    positionSaveTimer_->setSingleShot(true);
    connect(positionSaveTimer_, &QTimer::timeout, this, &DesktopWindow::saveItemPositions);

    labelRenameTimer_ = new QTimer(this);
    labelRenameTimer_->setSingleShot(true);
    connect(labelRenameTimer_, &QTimer::timeout, this, &DesktopWindow::triggerPendingLabelRename);

    loadItemPositions();

    const Settings& settings = static_cast<Application*>(qApp)->settings();
    setShadowHidden(settings.shadowHidden());

    proxyModel_ = new Fm::ProxyFolderModel();
    proxyModel_->setShowThumbnails(settings.showThumbnails());
    proxyModel_->setBackupAsHidden(settings.backupAsHidden());
    proxyModel_->setShowHidden(settings.desktopShowHidden());
    proxyModel_->sort(settings.desktopSortColumn(), settings.desktopSortOrder());
    proxyModel_->setFolderFirst(settings.desktopSortFolderFirst());
    proxyModel_->setHiddenLast(settings.desktopSortHiddenLast());
    setModel(proxyModel_);

    if(selectionModel()) {
        connect(
            selectionModel(),
            &QItemSelectionModel::selectionChanged,
            this,
            &DesktopWindow::onDesktopSelectionChanged);
    }

    connect(proxyModel_, &Fm::ProxyFolderModel::rowsInserted, this, &DesktopWindow::onRowsInserted);
    connect(proxyModel_, &Fm::ProxyFolderModel::rowsAboutToBeRemoved, this, &DesktopWindow::onRowsAboutToBeRemoved);
    connect(proxyModel_, &Fm::ProxyFolderModel::layoutChanged, this, &DesktopWindow::onLayoutChanged);
    connect(proxyModel_, &Fm::ProxyFolderModel::sortFilterChanged, this, &DesktopWindow::onModelSortFilterChanged);

    connect(this, &Fm::FolderView::inlineRenamed, this, &DesktopWindow::onInlineRenaming);
    connect(this, &Fm::FolderView::dropIsDecided, this, &DesktopWindow::onDecidingDrop);

    setDesktopFolder();

    listView_->installEventFilter(this);
    listView_->viewport()->installEventFilter(this);

    initShortcuts();
    applyShortcuts();

    if(static_cast<Application*>(qApp)->underWayland()) {
        SurfaceConfig cfg;
        cfg.layer = settings.surfaceLayer();
        cfg.scope = settings.layerNamespace();
        cfg.respectExclusiveZones = settings.respectExclusiveZones();
        cfg.keyboardFocus = settings.keyboardFocusMode();
        cfg.targetScreen = getDesktopScreen();
        DesktopSurface::configureWaylandLayer(this, cfg);
    }
}

DesktopWindow::~DesktopWindow() {
    cancelPendingLabelRename();
    if(quickLookDialog_) {
        quickLookDialog_->close();
        delete quickLookDialog_;
    }
    if(positionSaveTimer_) {
        positionSaveTimer_->stop();
    }
    if(positionsDirty_) {
        saveItemPositions();
    }

    destroyTrashMonitor();

    if(listView_) {
        if(listView_->viewport()) {
            listView_->viewport()->removeEventFilter(this);
        }
        listView_->removeEventFilter(this);
    }

    if(folder_) {
        disconnect(folder_.get(), nullptr, this, nullptr);
    }

    if(relayoutTimer_) {
        relayoutTimer_->stop();
        delete relayoutTimer_;
        relayoutTimer_ = nullptr;
    }

    if(proxyModel_) {
        delete proxyModel_;
        proxyModel_ = nullptr;
    }

    if(model_) {
        disconnect(model_, &Fm::FolderModel::filesAdded, this, &DesktopWindow::onFilesAdded);
        delete model_;
        model_ = nullptr;
    }
}

void DesktopWindow::installDesktopDelegate() {
    auto* oldDelegate = qobject_cast<Fm::FolderItemDelegate*>(
        listView_->itemDelegateForColumn(Fm::FolderModel::ColumnFileName));

    delegate_ = new DesktopItemDelegate(listView_, listView_);
    if(oldDelegate) {
        delegate_->setFileInfoRole(oldDelegate->fileInfoRole());
        delegate_->setIconInfoRole(oldDelegate->iconInfoRole());
        delegate_->setIconSize(oldDelegate->iconSize());
        delegate_->setMargins(oldDelegate->getMargins());
        delegate_->setShadowColor(oldDelegate->shadowColor());
    }
    else {
        delegate_->setFileInfoRole(Fm::FolderModel::FileInfoRole);
    }

    listView_->setItemDelegateForColumn(Fm::FolderModel::ColumnFileName, delegate_);

    // Preserve libfm-qt6 FolderView's inline rename commitment & inlineRenamed() signal.
    connect(
        delegate_,
        SIGNAL(closeEditor(QWidget*, QAbstractItemDelegate::EndEditHint)),
        this,
        SLOT(onClosingEditor(QWidget*, QAbstractItemDelegate::EndEditHint)));

    if(oldDelegate) {
        oldDelegate->deleteLater();
    }

    auto* app = static_cast<Application*>(qApp);
    if(app) {
        delegate_->setTheme(app->theme());
    }
    syncDelegateItemSize();
}

void DesktopWindow::syncDelegateItemSize() {
    if(!delegate_) {
        return;
    }
    const QSize cellSz = delegate_->computeCellSize(font());
    delegate_->setItemSize(cellSz);
}

void DesktopWindow::applyTheme(const DesktopTheme& theme) {
    if(delegate_) {
        delegate_->setTheme(theme);
    }
    if(quickLookDialog_) {
        quickLookDialog_->applyTheme(theme);
    }
    if(listView_ && listView_->viewport()) {
        listView_->viewport()->update();
    }
}

void DesktopWindow::cancelPendingLabelRename() {
    if(labelRenameTimer_) {
        labelRenameTimer_->stop();
    }
    pendingRenameIndex_ = QPersistentModelIndex();
}

void DesktopWindow::triggerPendingLabelRename() {
    if(desktopHideItems_ || !pendingRenameIndex_.isValid() || !listView_) {
        cancelPendingLabelRename();
        return;
    }
    if(delegate_ && delegate_->hasEditor()) {
        cancelPendingLabelRename();
        return;
    }
    const QModelIndexList sel = selectedIndexes();
    if(sel.size() == 1 && sel.constFirst() == pendingRenameIndex_) {
        const QModelIndex target = pendingRenameIndex_;
        cancelPendingLabelRename();
        listView_->setCurrentIndex(target);
        listView_->edit(target);
        return;
    }
    cancelPendingLabelRename();
}

void DesktopWindow::onDesktopSelectionChanged() {
    cancelPendingLabelRename();

    if(quickLookDialog_ && quickLookDialog_->isVisible()) {
        const auto files = selectedFiles();
        if(files.size() == 1 && files.front()) {
            quickLookDialog_->showFile(files.front(), false);
        }
    }
}

void DesktopWindow::enforceTransparency() {
    if(applyingTransparency_) {
        return;
    }
    applyingTransparency_ = true;
    DesktopSurface::prepareTransparentWidget(this, listView_);
    if(listView_ && fgColor_.isValid()) {
        QPalette pal = listView_->palette();
        pal.setBrush(QPalette::Text, fgColor_);
        listView_->setPalette(pal);
    }
    applyingTransparency_ = false;
}

void DesktopWindow::initShortcuts() {
    auto addActionShortcut = [this](const QString& actionName, auto slot) {
        auto* sc = new QShortcut(this);
        actionShortcuts_.insert(actionName, sc);
        connect(sc, &QShortcut::activated, this, slot);
    };

    addActionShortcut(QStringLiteral("actionOpen"), &DesktopWindow::onOpenActivated);
    addActionShortcut(QStringLiteral("actionCut"), &DesktopWindow::onCutActivated);
    addActionShortcut(QStringLiteral("actionCopy"), &DesktopWindow::onCopyActivated);
    addActionShortcut(QStringLiteral("actionCopyFullPath"), &DesktopWindow::onCopyFullPathActivated);
    addActionShortcut(QStringLiteral("actionPaste"), &DesktopWindow::onPasteActivated);
    addActionShortcut(QStringLiteral("actionSelectAll"), &DesktopWindow::selectAll);
    addActionShortcut(QStringLiteral("actionInvertSelection"), &DesktopWindow::invertSelection);
    addActionShortcut(QStringLiteral("actionDelete"), &DesktopWindow::onDeleteActivated);
    addActionShortcut(QStringLiteral("actionRename"), &DesktopWindow::onRenameActivated);
    addActionShortcut(QStringLiteral("actionFileProperties"), &DesktopWindow::onFilePropertiesActivated);
    addActionShortcut(QStringLiteral("actionCleanUp"), &DesktopWindow::cleanUpIcons);

    // Secondary macOS / keypad compatibility shortcuts.
    auto* propsEnter = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Enter), this);
    connect(propsEnter, &QShortcut::activated, this, &DesktopWindow::onFilePropertiesActivated);

    auto* propsMac = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_I), this);
    connect(propsMac, &QShortcut::activated, this, &DesktopWindow::onFilePropertiesActivated);

    auto* forceDelete = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Delete), this);
    connect(forceDelete, &QShortcut::activated, this, &DesktopWindow::onDeleteActivated);
}

void DesktopWindow::applyShortcuts() {
    const auto map = static_cast<Application*>(qApp)->shortcuts();
    for(auto it = actionShortcuts_.constBegin(); it != actionShortcuts_.constEnd(); ++it) {
        it.value()->setKey(map.value(it.key()));
    }
}

void DesktopWindow::setForeground(const QColor& color) {
    fgColor_ = color;
    if(delegate_) {
        DesktopTheme updated = delegate_->theme();
        updated.labelColor = color;
        delegate_->setTheme(updated);
    }
    enforceTransparency();
}

void DesktopWindow::setShadow(const QColor& color) {
    shadowColor_ = color;
    if(delegate_) {
        delegate_->setShadowColor(color);
        DesktopTheme updated = delegate_->theme();
        updated.labelShadowColor = color;
        delegate_->setTheme(updated);
    }
}

void DesktopWindow::setExclusionRects(const QVector<QRect>& rects) {
    if(exclusionRects_ == rects) {
        return;
    }
    exclusionRects_ = rects;
    queueRelayout();
}

void DesktopWindow::refreshNoctaliaWidgets() {
    auto* app = static_cast<Application*>(qApp);
    if(!app) {
        return;
    }
    const Settings& settings = app->settings();
    const WidgetTracker& tracker = app->widgetTracker();
    QScreen* scr = getDesktopScreen();
    const bool isPrimary = (!scr || scr == qApp->primaryScreen());
    const QSize logicalSize = !size().isEmpty()
                                  ? size()
                                  : (scr ? scr->geometry().size() : QSize());

    QVector<QRect> nextExclusions;
    if(settings.avoidNoctaliaWidgets()) {
        nextExclusions = tracker.layoutExclusionRects(
            screenName_, isPrimary, logicalSize, settings.widgetAvoidancePadding());
    }
    else {
        const int pad = std::max(0, settings.widgetAvoidancePadding());
        const QRect bounds(QPoint(0, 0), logicalSize);
        const QVector<QRect> manual = tracker.manualExclusionRects(screenName_);
        for(const QRect& r : manual) {
            const QRect expanded = r.adjusted(-pad, -pad, pad, pad);
            const QRect clipped = bounds.isEmpty() ? expanded : expanded.intersected(bounds);
            if(!clipped.isEmpty()) {
                nextExclusions.push_back(clipped);
            }
        }
    }
    setExclusionRects(nextExclusions);

    if(settings.passthroughWidgetInput()) {
        inputHoleRects_ = tracker.inputHoleRects(screenName_, isPrimary, logicalSize);
    }
    else {
        inputHoleRects_.clear();
    }
    syncInputRegion(false);
}

void DesktopWindow::syncInputRegion(bool force) {
    auto* app = static_cast<Application*>(qApp);
    if(!app || !app->underWayland() || !DesktopSurface::supportsInputRegionPassthrough()) {
        return;
    }
    if(!isVisible() || size().isEmpty()) {
        return;
    }
    if(inputHoleRects_.isEmpty()) {
        if(!hasAppliedInputRegion_) {
            return;
        }
        if(DesktopSurface::setInputHoleRects(this, {})) {
            lastAppliedInputHoles_.clear();
            lastAppliedInputSize_ = QSize();
            hasAppliedInputRegion_ = false;
        }
        return;
    }
    if(!force && hasAppliedInputRegion_
       && lastAppliedInputHoles_ == inputHoleRects_
       && lastAppliedInputSize_ == size()) {
        return;
    }
    if(DesktopSurface::setInputHoleRects(this, inputHoleRects_)) {
        lastAppliedInputHoles_ = inputHoleRects_;
        lastAppliedInputSize_ = size();
        hasAppliedInputRegion_ = true;
    }
}

void DesktopWindow::setDesktopFolder() {
    const QString desktopDir = XdgDir::readDesktopDir();
    if(folder_ && model_ && loadedDesktopDir_ == desktopDir) {
        return;
    }
    loadedDesktopDir_ = desktopDir;

    if(folder_) {
        if(model_) {
            disconnect(model_, &Fm::FolderModel::filesAdded, this, &DesktopWindow::onFilesAdded);
            if(proxyModel_) {
                proxyModel_->setSourceModel(nullptr);
            }
            delete model_;
            model_ = nullptr;
        }
        disconnect(folder_.get(), nullptr, this, nullptr);
        folder_.reset();
    }

    const QByteArray localBytes = desktopDir.toUtf8();
    const auto path = Fm::FilePath::fromLocalPath(localBytes.constData());
    model_ = new Fm::FolderModel();
    model_->setFolder(Fm::Folder::fromPath(path));
    model_->setShowFullName(false);
    folder_ = model_->folder();

    connect(folder_.get(), &Fm::Folder::startLoading, this, &DesktopWindow::onFolderStartLoading);
    connect(folder_.get(), &Fm::Folder::finishLoading, this, &DesktopWindow::onFolderFinishLoading);

    proxyModel_->setSourceModel(model_);

    onFolderStartLoading();
    if(folder_->isLoaded()) {
        onFolderFinishLoading();
    }
}

void DesktopWindow::updateFromSettings(Settings& settings, bool allowShortcutRemoval) {
    applyShortcuts();

    listView_->setUpdatesEnabled(false);

    applyViewSettings(settings);
    if(proxyModel_) {
        proxyModel_->setShowHidden(settings.desktopShowHidden());
        proxyModel_->setFolderFirst(settings.desktopSortFolderFirst());
        proxyModel_->setHiddenLast(settings.desktopSortHiddenLast());
        proxyModel_->sort(settings.desktopSortColumn(), settings.desktopSortOrder());
    }

    listView_->setMovement(
        settings.arrangeMode() == ArrangeMode::Free ? QListView::Free : QListView::Snap);

    fileLauncher_.setQuickExec(settings.quickExec());
    fileLauncher_.setFileManagerOverride(settings.fileManager());

    setDesktopFolder();
    setFont(settings.desktopFont());
    setForeground(settings.desktopFgColor());
    setShadow(settings.desktopShadowColor());
    if(delegate_) {
        delegate_->setMaxTextLines(settings.maxLabelLines());
        delegate_->setShowUntrustedBadge(settings.showUntrustedBadge());
        delegate_->setShowSymlinkBadge(settings.showSymlinkBadge());
        delegate_->setDimHiddenFiles(settings.shadowHidden());
        delegate_->setTheme(static_cast<Application*>(qApp)->theme());
        syncDelegateItemSize();
    }
    if(quickLookDialog_) {
        quickLookDialog_->applyTheme(static_cast<Application*>(qApp)->theme());
    }
    updateShortcutsFromSettings(settings, allowShortcutRemoval);

    const QString screenKey = static_cast<Application*>(qApp)->underWayland() ? screenName_ : QString();
    desktopHideItems_ = settings.desktopHideItems(screenKey);
    listView_->setVisible(!desktopHideItems_);
    if(desktopHideItems_) {
        listView_->clearFocus();
        setCursor(Qt::ArrowCursor);
    }

    if(static_cast<Application*>(qApp)->underWayland()) {
        SurfaceConfig cfg;
        cfg.layer = settings.surfaceLayer();
        cfg.scope = settings.layerNamespace();
        cfg.respectExclusiveZones = settings.respectExclusiveZones();
        cfg.keyboardFocus = settings.keyboardFocusMode();
        cfg.targetScreen = getDesktopScreen();
        DesktopSurface::updateWaylandLayer(this, cfg);
    }

    refreshNoctaliaWidgets();

    queueRelayout();
    update();
}

void DesktopWindow::updateShortcutsFromSettings(const Settings& settings, bool allowShortcutRemoval) {
    const QStringList ds = settings.desktopShortcuts();
    const QString desktopDir = XdgDir::readDesktopDir();
    Fm::FilePathList toRemove;

    auto scheduleRemove = [&](const QString& fileName) {
        const QString fullPath = desktopDir + QLatin1Char('/') + fileName;
        if(QFile::exists(fullPath)) {
            toRemove.push_back(Fm::FilePath::fromLocalPath(fullPath.toUtf8().constData()));
        }
    };

    if(ds.contains(QLatin1String("Trash")) && settings.useTrash()) {
        createTrashMonitor();
    }
    else {
        destroyTrashMonitor();
        if(allowShortcutRemoval) {
            scheduleRemove(QStringLiteral("trash-can.desktop"));
        }
    }

    if(ds.contains(QLatin1String("Home"))) {
        createHomeShortcut();
    }
    else if(allowShortcutRemoval) {
        scheduleRemove(QStringLiteral("user-home.desktop"));
    }

    if(ds.contains(QLatin1String("Computer"))) {
        createComputerShortcut();
    }
    else if(allowShortcutRemoval) {
        scheduleRemove(QStringLiteral("computer.desktop"));
    }

    if(ds.contains(QLatin1String("Network"))) {
        createNetworkShortcut();
    }
    else if(allowShortcutRemoval) {
        scheduleRemove(QStringLiteral("network.desktop"));
    }

    if(!toRemove.empty()) {
        Fm::FileOperation::deleteFiles(toRemove, false);
    }
}

void DesktopWindow::createLinkShortcut(
    const char* fileName,
    const QString& displayName,
    const QString& url,
    const char* iconName,
    const char* marker) {
    GKeyFile* kf = g_key_file_new();
    g_key_file_set_string(kf, "Desktop Entry", "Type", "Link");
    g_key_file_set_string(kf, "Desktop Entry", "URL", url.toUtf8().constData());
    g_key_file_set_string(kf, "Desktop Entry", "Icon", iconName);
    g_key_file_set_string(kf, "Desktop Entry", "Name", displayName.toUtf8().constData());
    g_key_file_set_string(kf, "Desktop Entry", kShortcutMarkerKey, marker);

    const QString dir = XdgDir::readDesktopDir();
    const QByteArray fullPath = (dir + QLatin1Char('/') + QString::fromLatin1(fileName)).toUtf8();
    g_key_file_save_to_file(kf, fullPath.constData(), nullptr);
    g_key_file_free(kf);
}

void DesktopWindow::createTrashShortcut(int items) {
    const char* iconName = (items > 0) ? "user-trash-full" : "user-trash";
    QString label;
    if(items <= 0) {
        label = tr("Trash");
    }
    else if(items == 1) {
        label = tr("Trash (1 item)");
    }
    else {
        label = tr("Trash (%n items)", nullptr, items);
    }
    createLinkShortcut("trash-can.desktop", label, QStringLiteral("trash:///"), iconName, "trash");
}

void DesktopWindow::createHomeShortcut() {
    const QString homeUri = QString::fromUtf8(Fm::FilePath::homeDir().uri().get());
    const QString label = QString::fromLocal8Bit(g_get_user_name());
    createLinkShortcut("user-home.desktop", label, homeUri, "user-home", "home");
}

void DesktopWindow::createComputerShortcut() {
    createLinkShortcut("computer.desktop", tr("Computer"), QStringLiteral("computer:///"), "computer", "computer");
}

void DesktopWindow::createNetworkShortcut() {
    createLinkShortcut("network.desktop", tr("Network"), QStringLiteral("network:///"), "folder-network", "network");
}

void DesktopWindow::createTrashMonitor() {
    if(trashMonitor_) {
        return;
    }
    const Fm::FilePath trashPath = Fm::FilePath::fromUri("trash:///");
    if(!g_file_query_exists(trashPath.gfile().get(), nullptr)) {
        return;
    }
    trashMonitor_ = g_file_monitor_directory(trashPath.gfile().get(), G_FILE_MONITOR_NONE, nullptr, nullptr);
    if(trashMonitor_) {
        if(!trashUpdateTimer_) {
            trashUpdateTimer_ = new QTimer(this);
            trashUpdateTimer_->setSingleShot(true);
            connect(trashUpdateTimer_, &QTimer::timeout, this, &DesktopWindow::updateTrashIcon);
        }
        updateTrashIcon();
        g_signal_connect(trashMonitor_, "changed", G_CALLBACK(onTrashChanged), this);
    }
}

void DesktopWindow::destroyTrashMonitor() {
    if(trashUpdateTimer_) {
        trashUpdateTimer_->stop();
        delete trashUpdateTimer_;
        trashUpdateTimer_ = nullptr;
    }
    if(trashMonitor_) {
        g_signal_handlers_disconnect_by_func(trashMonitor_, reinterpret_cast<gpointer>(G_CALLBACK(onTrashChanged)), this);
        g_object_unref(trashMonitor_);
        trashMonitor_ = nullptr;
    }
}

void DesktopWindow::onTrashChanged(
    GFileMonitor* /*monitor*/,
    GFile* /*gf*/,
    GFile* /*other*/,
    GFileMonitorEvent /*evt*/,
    DesktopWindow* pThis) {
    if(pThis && pThis->trashUpdateTimer_ && !pThis->trashUpdateTimer_->isActive()) {
        pThis->trashUpdateTimer_->start(kTrashUpdateDebounceMs);
    }
}

void DesktopWindow::updateTrashIcon() {
    if(listView_->isHidden()) {
        return;
    }
    struct UpdateTrashData {
        QPointer<DesktopWindow> desktop;
        Fm::FilePath trashPath;
        explicit UpdateTrashData(DesktopWindow* target)
            : desktop(target),
              trashPath(Fm::FilePath::fromUri("trash:///")) {}
    };

    auto* data = new UpdateTrashData(this);
    g_file_query_info_async(
        data->trashPath.gfile().get(),
        G_FILE_ATTRIBUTE_TRASH_ITEM_COUNT,
        G_FILE_QUERY_INFO_NONE,
        G_PRIORITY_LOW,
        nullptr,
        [](GObject* /*source*/, GAsyncResult* res, gpointer userData) {
            auto* payload = static_cast<UpdateTrashData*>(userData);
            if(DesktopWindow* win = payload->desktop.data()) {
                Fm::GFileInfoPtr info{
                    g_file_query_info_finish(payload->trashPath.gfile().get(), res, nullptr),
                    false};
                if(info) {
                    const guint32 count = g_file_info_get_attribute_uint32(info.get(), G_FILE_ATTRIBUTE_TRASH_ITEM_COUNT);
                    win->createTrashShortcut(static_cast<int>(count));
                }
            }
            delete payload;
        },
        data);
}

bool DesktopWindow::isManagedShortcut(const std::shared_ptr<const Fm::FileInfo>& file, QString* outMarker) const {
    if(!file || !file->isDesktopEntry()) {
        return false;
    }
    const auto local = file->path().localPath();
    if(!local) {
        return false;
    }
    const QString marker = readKeyFileString(local.get(), kShortcutMarkerKey);
    if(marker == QLatin1String("trash")
       || marker == QLatin1String("home")
       || marker == QLatin1String("computer")
       || marker == QLatin1String("network")) {
        if(outMarker) {
            *outMarker = marker;
        }
        return true;
    }
    return false;
}

bool DesktopWindow::isTrashCan(const std::shared_ptr<const Fm::FileInfo>& file) const {
    QString marker;
    if(isManagedShortcut(file, &marker) && marker == QLatin1String("trash")) {
        return true;
    }
    if(file && file->isDesktopEntry() && trashMonitor_ && file->name() == "trash-can.desktop") {
        const auto local = file->path().localPath();
        if(local && readKeyFileString(local.get(), "URL") == QLatin1String("trash:///")) {
            return true;
        }
    }
    return false;
}

std::optional<MountedVolumeInfo> DesktopWindow::volumeForFile(
    const std::shared_ptr<const Fm::FileInfo>& file) const {
    if(!file || !file->isDesktopEntry()) {
        return std::nullopt;
    }
    const QString qName = QString::fromStdString(file->name());
    if(!VolumeClassifier::isVolumeShortcutFileName(qName)) {
        return std::nullopt;
    }
    auto* app = static_cast<Application*>(qApp);
    return app ? app->volumeSource().findByFileName(qName) : std::nullopt;
}

void DesktopWindow::showVolumeProperties(
    const MountedVolumeInfo& vol,
    const std::shared_ptr<const Fm::FileInfo>& fallbackFile) {
    Fm::FilePathList targetPaths;
    targetPaths.push_back(Fm::FilePath::fromUri(vol.rootUri.toUtf8().constData()));
    auto* job = new Fm::FileInfoJob(std::move(targetPaths));
    job->setAutoDelete(false);
    QPointer<DesktopWindow> guard(this);
    connect(job, &Fm::Job::finished, qApp, [guard, job, fallbackFile]() {
        if(DesktopWindow* win = guard.data()) {
            if(!job->files().empty() && job->files().front()) {
                Fm::FilePropsDialog::showForFile(job->files().front(), win);
            }
            else if(fallbackFile) {
                Fm::FilePropsDialog::showForFile(fallbackFile, win);
            }
        }
        job->deleteLater();
    });
    job->runAsync();
}

void DesktopWindow::handleDropOntoVolume(
    const MountedVolumeInfo& vol,
    const Fm::FilePathList& paths,
    Qt::KeyboardModifiers modifiers) {
    if(paths.empty() || vol.rootUri.isEmpty()) {
        return;
    }
    const Fm::FilePath dest = Fm::FilePath::fromUri(vol.rootUri.toUtf8().constData());
    if(modifiers.testFlag(Qt::ShiftModifier)) {
        Fm::FileOperation::moveFiles(paths, dest, this);
    }
    else {
        // Match macOS Finder external-volume drop semantics: copy by default.
        Fm::FileOperation::copyFiles(paths, dest, this);
    }
}

void DesktopWindow::trustOurDesktopShortcut(const std::shared_ptr<const Fm::FileInfo>& file) const {
    if(!file || file->isTrustable()) {
        return;
    }
    const QString qName = QString::fromStdString(file->name());
    if(VolumeClassifier::isVolumeShortcutFileName(qName)) {
        const auto local = file->path().localPath();
        auto* app = static_cast<Application*>(qApp);
        if(local && app) {
            const QString url = readKeyFileString(local.get(), "URL");
            if(app->volumeSource().isActiveVolumeShortcut(qName, url)) {
                file->setTrustable(true);
            }
        }
        return;
    }
    QString marker;
    if(!isManagedShortcut(file, &marker)) {
        return;
    }
    const auto local = file->path().localPath();
    if(!local) {
        return;
    }
    const QString url = readKeyFileString(local.get(), "URL");
    const QString homeUri = QString::fromUtf8(Fm::FilePath::homeDir().uri().get());
    if((marker == QLatin1String("trash") && url == QLatin1String("trash:///"))
       || (marker == QLatin1String("computer") && url == QLatin1String("computer:///"))
       || (marker == QLatin1String("network") && url == QLatin1String("network:///"))
       || (marker == QLatin1String("home") && url == homeUri)) {
        file->setTrustable(true);
    }
}

void DesktopWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    refreshNoctaliaWidgets();
    if(!inputHoleRects_.isEmpty() || hasAppliedInputRegion_) {
        QTimer::singleShot(0, this, [this] { syncInputRegion(true); });
    }
    queueRelayout(100);
}

void DesktopWindow::onFileClicked(int type, const std::shared_ptr<const Fm::FileInfo>& fileInfo) {
    if(desktopHideItems_) {
        if(type == Fm::FolderView::ActivatedClick) {
            return;
        }
        QMenu menu(this);
        addDesktopActions(&menu);
        menu.exec(QCursor::pos());
        return;
    }

    if(fileInfo && type == Fm::FolderView::ContextMenuClick && hasSelection()) {
        if(const auto vol = volumeForFile(fileInfo); vol.has_value() && selectedIndexes().size() == 1) {
            auto* app = static_cast<Application*>(qApp);
            const Settings& settings = app->settings();
            QMenu menu(this);

            QAction* openAct = menu.addAction(QIcon::fromTheme(QStringLiteral("document-open")), tr("Open"));
            connect(openAct, &QAction::triggered, this, [this, fileInfo] {
                onFileClicked(Fm::FolderView::ActivatedClick, fileInfo);
            });

            if(!vol->localPath.isEmpty()) {
                QAction* termAct = menu.addAction(
                    QIcon::fromTheme(QStringLiteral("utilities-terminal")),
                    tr("Open in Terminal"));
                const QString localPath = vol->localPath;
                connect(termAct, &QAction::triggered, this, [app, localPath] {
                    app->openFolderInTerminal(Fm::FilePath::fromLocalPath(localPath.toUtf8().constData()));
                });
            }

            QAction* quickLookAct = menu.addAction(
                QIcon::fromTheme(QStringLiteral("quickview"), QIcon::fromTheme(QStringLiteral("document-preview"))),
                tr("Quick Look"));
            quickLookAct->setShortcut(QKeySequence(Qt::Key_Space));
            connect(quickLookAct, &QAction::triggered, this, &DesktopWindow::onQuickLookActivated);

            if(settings.arrangeMode() != ArrangeMode::KeepSorted && !settings.allSticky()) {
                menu.addSeparator();
                QAction* stickAct = menu.addAction(tr("Stic&k to Current Position"));
                stickAct->setCheckable(true);
                stickAct->setChecked(customItemPos_.contains(fileInfo->name()));
                connect(stickAct, &QAction::toggled, this, &DesktopWindow::onStickToCurrentPos);
            }

            menu.addSeparator();
            const QString detachLabel = vol->canEject
                                            ? tr("Eject \"%1\"").arg(vol->displayName)
                                            : tr("Unmount \"%1\"").arg(vol->displayName);
            QAction* detachAct = menu.addAction(QIcon::fromTheme(QStringLiteral("media-eject")), detachLabel);
            detachAct->setEnabled(vol->canEject || vol->canUnmount);
            const QString rootUri = vol->rootUri;
            connect(detachAct, &QAction::triggered, this, [this, app, rootUri] {
                app->volumeSource().ejectOrUnmount(rootUri, this);
            });

            QAction* infoAct = menu.addAction(
                QIcon::fromTheme(QStringLiteral("document-properties")),
                tr("Get Info"));
            const MountedVolumeInfo volCopy = *vol;
            connect(infoAct, &QAction::triggered, this, [this, volCopy, fileInfo] {
                showVolumeProperties(volCopy, fileInfo);
            });

            menu.exec(QCursor::pos());
            return;
        }

        QString marker;
        if(isManagedShortcut(fileInfo, &marker)) {
            const Settings& settings = static_cast<Application*>(qApp)->settings();
            QMenu menu(this);
            QAction* openAct = menu.addAction(QIcon::fromTheme(QStringLiteral("document-open")), tr("Open"));
            connect(openAct, &QAction::triggered, this, [this, fileInfo] {
                onFileClicked(Fm::FolderView::ActivatedClick, fileInfo);
            });

            if(settings.arrangeMode() != ArrangeMode::KeepSorted && !settings.allSticky()) {
                QAction* stickAct = menu.addAction(tr("Stic&k to Current Position"));
                stickAct->setCheckable(true);
                stickAct->setChecked(customItemPos_.contains(fileInfo->name()));
                connect(stickAct, &QAction::toggled, this, &DesktopWindow::onStickToCurrentPos);
            }

            if(marker == QLatin1String("trash")) {
                menu.addSeparator();
                QAction* emptyAct = menu.addAction(QIcon::fromTheme(QStringLiteral("trash-empty")), tr("Empty Trash"));
                if(readTrashIconIsEmpty(fileInfo)) {
                    emptyAct->setEnabled(false);
                }
                connect(emptyAct, &QAction::triggered, this, [this] {
                    const Settings& s = static_cast<Application*>(qApp)->settings();
                    Fm::FilePathList files;
                    files.push_back(Fm::FilePath::fromUri("trash:///"));
                    Fm::FileOperation::deleteFiles(std::move(files), s.confirmDelete(), this);
                });
            }

            menu.exec(QCursor::pos());
            return;
        }
    }

    DesktopView::onFileClicked(type, fileInfo);
}

void DesktopWindow::prepareFileMenu(Fm::FileMenu* menu) {
    DesktopView::prepareFileMenu(menu);

    const auto files = menu->files();
    if(files.size() == 1) {
        auto* quickLookAct = new QAction(
            QIcon::fromTheme(QStringLiteral("quickview"), QIcon::fromTheme(QStringLiteral("document-preview"))),
            tr("Quick Look"),
            menu);
        quickLookAct->setShortcut(QKeySequence(Qt::Key_Space));
        connect(quickLookAct, &QAction::triggered, this, &DesktopWindow::onQuickLookActivated);
        QAction* anchorAct = menu->openWithMenuAction() ? menu->openWithMenuAction() : menu->separator1();
        menu->insertAction(anchorAct, quickLookAct);
    }

    const Settings& settings = static_cast<Application*>(qApp)->settings();
    if(settings.arrangeMode() != ArrangeMode::KeepSorted && !settings.allSticky()) {
        auto* stickAct = new QAction(tr("Stic&k to Current Position"), menu);
        stickAct->setCheckable(true);
        menu->insertSeparator(menu->separator2());
        menu->insertAction(menu->separator2(), stickAct);

        bool allPinned = true;
        for(const auto& file : files) {
            if(!customItemPos_.contains(file->name())) {
                allPinned = false;
                break;
            }
        }
        stickAct->setChecked(allPinned && !files.empty());
        connect(stickAct, &QAction::toggled, this, &DesktopWindow::onStickToCurrentPos);
    }
}

void DesktopWindow::prepareFolderMenu(Fm::FolderMenu* menu) {
    DesktopView::prepareFolderMenu(menu);
    menu->removeAction(menu->propertiesAction());
    addDesktopActions(menu);

    if(QAction* showHiddenAct = menu->showHiddenAction()) {
        connect(showHiddenAct, &QAction::triggered, this, [](bool checked) {
            static_cast<Application*>(qApp)->settings().setDesktopShowHidden(checked);
        });
    }
}

void DesktopWindow::addDesktopActions(QMenu* menu) {
    Settings& settings = static_cast<Application*>(qApp)->settings();

    if(!desktopHideItems_) {
        if(settings.arrangeMode() != ArrangeMode::KeepSorted) {
            QAction* cleanUpAct = menu->addAction(QIcon::fromTheme(QStringLiteral("view-grid")), tr("Clean Up"));
            connect(cleanUpAct, &QAction::triggered, this, &DesktopWindow::cleanUpIcons);
        }

        QMenu* arrangeMenu = menu->addMenu(tr("Arrange Mode"));
        auto* arrangeGroup = new QActionGroup(arrangeMenu);
        arrangeGroup->setExclusive(true);

        auto addMode = [&](const QString& label, ArrangeMode mode) {
            QAction* act = arrangeMenu->addAction(label);
            act->setCheckable(true);
            act->setChecked(settings.arrangeMode() == mode);
            arrangeGroup->addAction(act);
            connect(act, &QAction::triggered, this, [mode] {
                auto* app = static_cast<Application*>(qApp);
                app->settings().setArrangeMode(mode);
                app->settings().save();
                app->updateDesktopsFromSettings(false);
            });
        };

        addMode(tr("Snap to Grid"), ArrangeMode::SnapToGrid);
        addMode(tr("Keep Sorted"), ArrangeMode::KeepSorted);
        addMode(tr("Free Placement"), ArrangeMode::Free);
    }

    QAction* hideAct = menu->addAction(tr("Hide Desktop Items"));
    hideAct->setCheckable(true);
    hideAct->setChecked(desktopHideItems_);
    connect(hideAct, &QAction::triggered, this, &DesktopWindow::toggleItemsHidden);

    if(!desktopHideItems_) {
        menu->addSeparator();
        QAction* launcherAct = menu->addAction(QIcon::fromTheme(QStringLiteral("application-x-executable")), tr("Create Launcher..."));
        connect(launcherAct, &QAction::triggered, this, &DesktopWindow::onCreatingShortcut);
    }

    if(settings.showNoctaliaMenuActions() && NoctaliaBridge::isAvailable()) {
        menu->addSeparator();
        QAction* wallpaperAct = menu->addAction(
            QIcon::fromTheme(QStringLiteral("preferences-desktop-wallpaper")),
            tr("Change Wallpaper..."));
        connect(wallpaperAct, &QAction::triggered, this, [] {
            NoctaliaBridge::openWallpaperPicker();
        });

        QAction* widgetsAct = menu->addAction(
            QIcon::fromTheme(QStringLiteral("preferences-desktop-icons")),
            tr("Edit Desktop Widgets..."));
        connect(widgetsAct, &QAction::triggered, this, [] {
            NoctaliaBridge::openWidgetsEditor();
        });
    }

    menu->addSeparator();
    QAction* prefAct = menu->addAction(
        QIcon::fromTheme(QStringLiteral("preferences-desktop")),
        tr("Desktop Preferences..."));
    connect(prefAct, &QAction::triggered, this, &DesktopWindow::onDesktopPreferences);
}

void DesktopWindow::setItemsHidden(bool hidden) {
    if(desktopHideItems_ == hidden) {
        return;
    }
    desktopHideItems_ = hidden;
    Settings& settings = static_cast<Application*>(qApp)->settings();
    const QString screenKey = static_cast<Application*>(qApp)->underWayland() ? screenName_ : QString();
    settings.setDesktopHideItems(desktopHideItems_, screenKey);
    listView_->setVisible(!desktopHideItems_);

    if(!desktopHideItems_) {
        listView_->setUpdatesEnabled(false);
        listView_->setFocus();
        if(trashMonitor_) {
            updateTrashIcon();
        }
        queueRelayout();
    }
    else {
        listView_->clearFocus();
        setCursor(Qt::ArrowCursor);
    }
    update();
}

void DesktopWindow::toggleItemsHidden() {
    setItemsHidden(!desktopHideItems_);
}

void DesktopWindow::cleanUpIcons() {
    customItemPos_.clear();
    customPosStorage_.clear();
    positionsDirty_ = true;
    saveItemPositions();
    queueRelayout();
}

void DesktopWindow::selectAll() {
    if(!desktopHideItems_) {
        FolderView::selectAll();
    }
}

void DesktopWindow::invertSelection() {
    if(!desktopHideItems_) {
        FolderView::invertSelection();
    }
}

void DesktopWindow::onOpenActivated() {
    if(desktopHideItems_) {
        return;
    }
    auto files = selectedFiles();
    if(!files.empty()) {
        launchFiles(std::move(files));
    }
}

void DesktopWindow::onQuickLookActivated() {
    if(desktopHideItems_) {
        return;
    }
    const auto files = selectedFiles();
    if(files.empty()) {
        if(quickLookDialog_ && quickLookDialog_->isVisible()) {
            quickLookDialog_->hide();
        }
        return;
    }

    QString cmd = static_cast<Application*>(qApp)->settings().quickLookCommand();
    if(cmd.isEmpty()) {
        static const QStringList externalHelpers = {
            QStringLiteral("sushi"),
            QStringLiteral("gloobus-preview")
        };
        for(const QString& helper : externalHelpers) {
            const QString found = QStandardPaths::findExecutable(helper);
            if(!found.isEmpty()) {
                cmd = found;
                break;
            }
        }
    }

    if(!cmd.isEmpty()) {
        QStringList parts = QProcess::splitCommand(cmd);
        if(!parts.isEmpty()) {
            const QString program = parts.takeFirst();
            for(const auto& info : files) {
                if(!info) {
                    continue;
                }
                if(auto local = info->path().localPath()) {
                    parts.append(QString::fromUtf8(local.get()));
                }
            }
            if(QProcess::startDetached(program, parts)) {
                return;
            }
        }
    }

    // Built-in lightweight macOS-style Quick Look dialog with Space toggle semantics.
    const auto& firstFile = files.front();
    if(!firstFile) {
        return;
    }
    const auto local = firstFile->path().localPath();
    const QString targetPath = local
                                   ? QString::fromUtf8(local.get())
                                   : QString::fromUtf8(firstFile->path().toString().get());

    if(quickLookDialog_ && quickLookDialog_->isVisible() && quickLookDialog_->currentPath() == targetPath) {
        quickLookDialog_->hide();
        return;
    }

    if(!quickLookDialog_) {
        quickLookDialog_ = new QuickLookDialog(this);
        quickLookDialog_->setOpenCallback([this](const std::shared_ptr<const Fm::FileInfo>& info) {
            if(info) {
                Fm::FileInfoList toLaunch;
                toLaunch.push_back(info);
                launchFiles(std::move(toLaunch));
            }
        });
    }
    quickLookDialog_->applyTheme(static_cast<Application*>(qApp)->theme());
    quickLookDialog_->showFile(firstFile, true);
}

void DesktopWindow::onCreatingShortcut() {
    auto* dlg = new DesktopEntryDialog(this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    connect(dlg, &DesktopEntryDialog::desktopEntryCreated, this, [this](const Fm::FilePath&, const QString& name) {
        filesToTrust_.append(name);
    });
    dlg->show();
    if(!static_cast<Application*>(qApp)->underWayland()) {
        dlg->raise();
        dlg->activateWindow();
    }
}

void DesktopWindow::onDesktopPreferences() {
    static_cast<Application*>(qApp)->openPreferences(QStringLiteral("general"));
}

void DesktopWindow::onRowsInserted(const QModelIndex& /*parent*/, int /*start*/, int /*end*/) {
    queueRelayout(100);
}

void DesktopWindow::onRowsAboutToBeRemoved(const QModelIndex& /*parent*/, int /*start*/, int /*end*/) {
    if(!customItemPos_.empty()) {
        bool changed = false;
        const QString desktopDir = XdgDir::readDesktopDir() + QLatin1Char('/');
        for(auto it = customItemPos_.cbegin(); it != customItemPos_.cend();) {
            const QString entryName = QString::fromStdString(it->first);
            if(VolumeClassifier::isVolumeShortcutFileName(entryName)) {
                // Keep saved volume positions across unmount/remount and clean exit.
                ++it;
                continue;
            }
            if(!QFile::exists(desktopDir + entryName)) {
                it = customItemPos_.erase(it);
                changed = true;
            }
            else {
                ++it;
            }
        }
        if(changed) {
            storeCustomPos();
        }
    }
    queueRelayout(100);
}

void DesktopWindow::onLayoutChanged() {
    queueRelayout();
}

void DesktopWindow::onModelSortFilterChanged() {
    Settings& settings = static_cast<Application*>(qApp)->settings();
    settings.setDesktopSortColumn(static_cast<Fm::FolderModel::ColumnId>(proxyModel_->sortColumn()));
    settings.setDesktopSortOrder(proxyModel_->sortOrder());
    settings.setDesktopSortFolderFirst(proxyModel_->folderFirst());
    settings.setDesktopSortHiddenLast(proxyModel_->hiddenLast());
}

void DesktopWindow::onFolderStartLoading() {
    if(model_) {
        disconnect(model_, &Fm::FolderModel::filesAdded, this, &DesktopWindow::onFilesAdded);
    }
}

void DesktopWindow::onFolderFinishLoading() {
    QTimer::singleShot(10, this, [this] {
        if(model_) {
            connect(model_, &Fm::FolderModel::filesAdded, this, &DesktopWindow::onFilesAdded);
        }
        if(selectionModel()) {
            selectionModel()->clearCurrentIndex();
        }
        queueRelayout();
    });
}

void DesktopWindow::onFilesAdded(const Fm::FileInfoList files) {
    if(!static_cast<Application*>(qApp)->settings().selectNewFiles()) {
        return;
    }
    if(!selectionTimer_) {
        selectionTimer_ = new QTimer(this);
        selectionTimer_->setSingleShot(true);
        if(selectFiles(files, false)) {
            selectionTimer_->start(200);
        }
    }
    else if(selectFiles(files, selectionTimer_->isActive())) {
        selectionTimer_->start(200);
    }
}

QRect DesktopWindow::getWorkArea(QScreen* screen) const {
    QRect area;
    if(static_cast<Application*>(qApp)->underWayland()) {
        // Under Wayland with exclusive_zone = 0, the compositor configures our surface size
        // already subtracting Noctalia bar and dock reserved zones.
        const QSize surfaceSize = size().isEmpty() && screen ? screen->availableGeometry().size() : size();
        area = QRect(QPoint(0, 0), surfaceSize);
    }
    else if(screen) {
        area = QRect(QPoint(0, 0), screen->availableGeometry().size());
    }
    else {
        area = rect();
    }

    QMargins margins = static_cast<Application*>(qApp)->settings().workAreaMargins();
    if(layoutDirection() == Qt::RightToLeft) {
        const int tmp = margins.left();
        margins.setLeft(margins.right());
        margins.setRight(tmp);
    }
    return area.marginsRemoved(margins);
}

LayoutConfig DesktopWindow::buildLayoutConfig(QScreen* screen) const {
    const Settings& settings = static_cast<Application*>(qApp)->settings();
    auto* delegate = static_cast<Fm::FolderItemDelegate*>(listView_->itemDelegateForColumn(0));

    LayoutConfig cfg;
    cfg.workArea = getWorkArea(screen);
    cfg.cellSize = delegate ? delegate->itemSize() : QSize(96, 96);
    cfg.spacing = listView_->spacing();
    cfg.anchor = settings.layoutAnchor();
    cfg.arrangeMode = settings.arrangeMode();
    cfg.exclusionRects = exclusionRects_;
    return cfg;
}

void DesktopWindow::removeBottomGap() {
    QScreen* screen = getDesktopScreen();
    if(!screen && size().isEmpty()) {
        return;
    }
    const QRect workArea = getWorkArea(screen);
    const int workAreaHeight = workArea.height();
    if(workAreaHeight <= 0) {
        return;
    }

    auto* delegate = static_cast<Fm::FolderItemDelegate*>(listView_->itemDelegateForColumn(0));
    if(!delegate) {
        return;
    }
    syncDelegateItemSize();
    const Settings& settings = static_cast<Application*>(qApp)->settings();
    QSize cellMargins = getMargins();
    const QSize itemSize = delegate->itemSize();
    const int cellHeight = itemSize.height() + listView_->spacing();
    if(cellHeight <= 0) {
        return;
    }

    const int iconCount = workAreaHeight / cellHeight;
    if(iconCount <= 0) {
        return;
    }
    const int bottomGap = workAreaHeight % cellHeight;

    const qreal exactSub = static_cast<qreal>(cellHeight - bottomGap)
                           / static_cast<qreal>(2 * iconCount + 2);
    const int subtrahend = static_cast<int>(std::ceil(exactSub));
    const int minV = settings.desktopCellMargins().height();

    if(subtrahend > 0 && cellMargins.height() - subtrahend >= minV) {
        cellMargins -= QSize(0, subtrahend);
    }
    else {
        cellMargins += QSize(0, (bottomGap / iconCount) / 2);
    }

    delegate->setMargins(cellMargins);
    setMargins(cellMargins);
    // Restore our maxLabelLines-aware cell size after FolderView::setMargins() updates grid size.
    syncDelegateItemSize();
    setShadow(settings.desktopShadowColor());
}

void DesktopWindow::relayoutItems() {
    if(relayoutTimer_) {
        relayoutTimer_->deleteLater();
        relayoutTimer_ = nullptr;
    }
    if(!proxyModel_) {
        return;
    }

    QScreen* screen = getDesktopScreen();
    if(!screen && size().isEmpty()) {
        return;
    }

    const LayoutConfig cfg = buildLayoutConfig(screen);
    if(cfg.workArea.isEmpty()) {
        if(!listView_->updatesEnabled()) {
            listView_->setUpdatesEnabled(true);
        }
        return;
    }

    retrieveCustomPos();

    const Settings& settings = static_cast<Application*>(qApp)->settings();
    const bool volumesFirst = settings.volumesFirst();
    const int rowCount = proxyModel_->rowCount();
    std::vector<LayoutItem> layoutItems;
    layoutItems.reserve(static_cast<size_t>(rowCount));
    std::vector<QModelIndex> rowIndexes;
    rowIndexes.reserve(static_cast<size_t>(rowCount));

    std::vector<LayoutItem> regularItems;
    std::vector<QModelIndex> regularIndexes;
    if(volumesFirst) {
        regularItems.reserve(static_cast<size_t>(rowCount));
        regularIndexes.reserve(static_cast<size_t>(rowCount));
    }

    for(int row = 0; row < rowCount; ++row) {
        const QModelIndex idx = proxyModel_->index(row, 0);
        auto file = proxyModel_->fileInfoFromIndex(idx);
        if(!file) {
            continue;
        }
        const std::string name = file->name();
        const QString qName = QString::fromStdString(name);
        if(filesToTrust_.contains(qName)) {
            file->setTrustable(true);
            filesToTrust_.removeAll(qName);
        }
        else if(file->isDesktopEntry()) {
            trustOurDesktopShortcut(file);
        }

        const QVariant sizeHint = idx.data(Qt::SizeHintRole);
        const int visualWidth = sizeHint.isValid() ? sizeHint.toSize().width() : cfg.cellSize.width();
        LayoutItem item{name, visualWidth};
        if(volumesFirst && !volumeForFile(file).has_value()) {
            regularItems.push_back(std::move(item));
            regularIndexes.push_back(idx);
        }
        else {
            layoutItems.push_back(std::move(item));
            rowIndexes.push_back(idx);
        }
    }

    if(volumesFirst && !regularItems.empty()) {
        layoutItems.insert(
            layoutItems.end(),
            std::make_move_iterator(regularItems.begin()),
            std::make_move_iterator(regularItems.end()));
        rowIndexes.insert(rowIndexes.end(), regularIndexes.begin(), regularIndexes.end());
    }

    const bool stickAll = settings.allSticky() && cfg.arrangeMode != ArrangeMode::KeepSorted;
    const size_t beforeCustomCount = customItemPos_.size();
    const auto positions = IconLayoutEngine::computeLayout(cfg, layoutItems, customItemPos_, stickAll);

    if(stickAll && customItemPos_.size() != beforeCustomCount) {
        for(const auto& entry : customItemPos_) {
            customPosStorage_[entry.first] = entry.second;
        }
        positionsDirty_ = true;
        if(positionSaveTimer_) {
            positionSaveTimer_->start(kPositionSaveDebounceMs);
        }
    }

    for(size_t i = 0; i < layoutItems.size(); ++i) {
        const auto it = positions.find(layoutItems[i].name);
        if(it == positions.cend()) {
            continue;
        }
        const int xOffset = (cfg.cellSize.width() - layoutItems[i].visualWidth) / 2;
        listView_->setPositionForIndex(it->second + QPoint(xOffset, 0), rowIndexes[i]);
    }

    if(rowCount > 0 && !listView_->currentIndex().isValid() && selectionModel()) {
        const QVector<QPoint> cells = IconLayoutEngine::orderedCells(cfg, true);
        for(const QPoint& cellPos : cells) {
            const QPoint probe(
                cellPos.x() + cfg.cellSize.width() / 2,
                cellPos.y() + listView_->spacing() / 2 + getMargins().height() + 1);
            const QModelIndex idx = listView_->indexAt(probe);
            if(idx.isValid()) {
                selectionModel()->setCurrentIndex(idx, QItemSelectionModel::Current);
                break;
            }
        }
    }

    if(!listView_->updatesEnabled()) {
        listView_->setUpdatesEnabled(true);
    }
    listView_->viewport()->update();
}

QString DesktopWindow::positionsConfigFilePath() const {
    const Settings& settings = static_cast<Application*>(qApp)->settings();
    const QString key = sanitizeScreenKey(screenName_, screenIndex_);
    return QStringLiteral("%1/desktop-items-%2.conf")
        .arg(Settings::profileDir(settings.profileName(), false), key);
}

void DesktopWindow::loadItemPositions() {
    customPosStorage_.clear();
    const QString filePath = positionsConfigFilePath();
    if(!QFile::exists(filePath)) {
        return;
    }
    QSettings file(filePath, QSettings::IniFormat);
    const QStringList names = file.childGroups();
    for(const QString& name : names) {
        file.beginGroup(name);
        if(file.contains(QStringLiteral("pos"))) {
            customPosStorage_[name.toStdString()] = file.value(QStringLiteral("pos")).toPoint();
        }
        file.endGroup();
    }
    positionsDirty_ = false;
}

void DesktopWindow::retrieveCustomPos() {
    QScreen* screen = getDesktopScreen();
    if(!screen && size().isEmpty()) {
        return;
    }
    const LayoutConfig cfg = buildLayoutConfig(screen);
    const QString desktopDir = XdgDir::readDesktopDir() + QLatin1Char('/');
    customItemPos_ = IconLayoutEngine::normalizeCustomPositions(
        cfg,
        customPosStorage_,
        [&desktopDir](const std::string& name) {
            return QFile::exists(desktopDir + QString::fromStdString(name));
        });
}

void DesktopWindow::saveItemPositions() {
    const QString filePath = positionsConfigFilePath();
    QDir().mkpath(QFileInfo(filePath).absolutePath());
    QSettings file(filePath, QSettings::IniFormat);
    file.clear();

    for(const auto& entry : customPosStorage_) {
        file.beginGroup(QString::fromStdString(entry.first));
        file.setValue(QStringLiteral("pos"), entry.second);
        file.endGroup();
    }
    file.sync();
    positionsDirty_ = false;
}

void DesktopWindow::storeCustomPos(bool scheduleSave) {
    std::unordered_map<std::string, QPoint> updated = customItemPos_;
    for(const auto& entry : customPosStorage_) {
        if(VolumeClassifier::isVolumeShortcutFileName(QString::fromStdString(entry.first))
           && !updated.contains(entry.first)) {
            updated.emplace(entry.first, entry.second);
        }
    }
    customPosStorage_ = std::move(updated);
    positionsDirty_ = true;
    if(scheduleSave && positionSaveTimer_) {
        positionSaveTimer_->start(kPositionSaveDebounceMs);
    }
}

void DesktopWindow::onInlineRenaming(const QString& oldName, const QString& newName) {
    const std::string oldKey = oldName.toStdString();
    const auto it = customItemPos_.find(oldKey);
    if(it != customItemPos_.cend()) {
        const QPoint pos = it->second;
        customItemPos_.erase(it);
        customItemPos_[newName.toStdString()] = pos;
        storeCustomPos();
    }
}

void DesktopWindow::onStickToCurrentPos(bool toggled) {
    const QModelIndexList indexes = listView_->selectionModel()->selectedIndexes();
    if(indexes.isEmpty()) {
        return;
    }
    const LayoutConfig cfg = buildLayoutConfig(getDesktopScreen());
    bool needRelayout = false;
    for(const QModelIndex& idx : indexes) {
        if(auto file = proxyModel_->fileInfoFromIndex(idx)) {
            const std::string name = file->name();
            if(toggled) {
                QPoint p = listView_->rectForIndex(idx).topLeft();
                customItemPos_[name] = (cfg.arrangeMode == ArrangeMode::Free)
                                           ? IconLayoutEngine::clampFreePosition(cfg, p)
                                           : IconLayoutEngine::alignToGrid(cfg, p);
            }
            else if(customItemPos_.erase(name) > 0) {
                customPosStorage_.erase(name);
                needRelayout = true;
            }
        }
    }
    storeCustomPos();
    if(needRelayout) {
        relayoutItems();
    }
}

void DesktopWindow::queueRelayout(int delayMs) {
    removeBottomGap();
    if(!relayoutTimer_) {
        if(listView_->updatesEnabled()) {
            listView_->setUpdatesEnabled(false);
        }
        relayoutTimer_ = new QTimer(this);
        relayoutTimer_->setSingleShot(true);
        connect(relayoutTimer_, &QTimer::timeout, this, &DesktopWindow::relayoutItems);
        relayoutTimer_->start(delayMs);
    }
}

void DesktopWindow::onCutActivated() {
    if(desktopHideItems_) {
        return;
    }
    const auto paths = selectedFilePaths();
    if(!paths.empty()) {
        Fm::cutFilesToClipboard(paths);
    }
}

void DesktopWindow::onCopyActivated() {
    if(desktopHideItems_) {
        return;
    }
    const auto paths = selectedFilePaths();
    if(!paths.empty()) {
        Fm::copyFilesToClipboard(paths);
    }
}

void DesktopWindow::onCopyFullPathActivated() {
    if(desktopHideItems_) {
        return;
    }
    const auto paths = selectedFilePaths();
    if(paths.size() == 1) {
        QApplication::clipboard()->setText(
            QString::fromUtf8(paths.front().toString().get()),
            QClipboard::Clipboard);
    }
}

void DesktopWindow::onPasteActivated() {
    if(desktopHideItems_) {
        return;
    }
    Fm::pasteFilesFromClipboard(path());
}

void DesktopWindow::onDeleteActivated() {
    if(desktopHideItems_) {
        return;
    }
    const auto files = selectedFiles();
    Fm::FilePathList paths;
    paths.reserve(files.size());
    for(const auto& info : files) {
        if(info && !volumeForFile(info).has_value()) {
            paths.push_back(info->path());
        }
    }
    if(paths.empty()) {
        return;
    }
    const Settings& settings = static_cast<Application*>(qApp)->settings();
    const bool shiftPressed = (qApp->keyboardModifiers() & Qt::ShiftModifier) != 0;
    if(settings.useTrash() && !shiftPressed) {
        Fm::FileOperation::trashFiles(paths, settings.confirmTrash(), this);
    }
    else {
        Fm::FileOperation::deleteFiles(paths, settings.confirmDelete(), this);
    }
}

void DesktopWindow::onRenameActivated() {
    if(desktopHideItems_) {
        return;
    }
    if(selectedIndexes().size() == 1) {
        const QModelIndex cur = listView_->currentIndex();
        if(cur.isValid()) {
            const auto info = proxyModel_ ? proxyModel_->fileInfoFromIndex(cur) : nullptr;
            if(volumeForFile(info).has_value()) {
                return;
            }
            listView_->edit(cur);
            return;
        }
    }
    const auto files = selectedFiles();
    for(const auto& info : files) {
        if(volumeForFile(info).has_value()) {
            continue;
        }
        if(!Fm::renameFile(info, this)) {
            break;
        }
    }
}

void DesktopWindow::onFilePropertiesActivated() {
    if(desktopHideItems_) {
        return;
    }
    auto files = selectedFiles();
    if(files.size() == 1) {
        if(const auto vol = volumeForFile(files.front()); vol.has_value()) {
            showVolumeProperties(*vol, files.front());
            return;
        }
    }
    if(!files.empty()) {
        Fm::FilePropsDialog::showForFiles(std::move(files));
    }
}

QModelIndex DesktopWindow::navigateWithKey(int key, Qt::KeyboardModifiers modifiers, const QModelIndex& start) {
    if(!proxyModel_ || proxyModel_->rowCount() == 0) {
        return QModelIndex();
    }

    const QModelIndex curIdx = start.isValid() ? start : listView_->currentIndex();
    if(!curIdx.isValid()) {
        const QModelIndex first = proxyModel_->index(0, 0);
        if(first.isValid() && selectionModel()) {
            selectionModel()->setCurrentIndex(first, QItemSelectionModel::ClearAndSelect);
        }
        return first;
    }

    const LayoutConfig cfg = buildLayoutConfig(getDesktopScreen());
    const QRect curRect = listView_->visualRect(curIdx);
    const QPoint curCenter = curRect.center();
    const int rowCount = proxyModel_->rowCount();
    const bool topRight = (cfg.anchor == LayoutAnchor::TopRight);

    auto collectOrdered = [&]() {
        std::vector<QModelIndex> all;
        all.reserve(static_cast<size_t>(rowCount));
        for(int r = 0; r < rowCount; ++r) {
            all.push_back(proxyModel_->index(r, 0));
        }
        const int colTol = std::max(8, cfg.cellSize.width() / 2);
        std::sort(all.begin(), all.end(), [&](const QModelIndex& a, const QModelIndex& b) {
            const QPoint ca = listView_->visualRect(a).center();
            const QPoint cb = listView_->visualRect(b).center();
            if(std::abs(ca.x() - cb.x()) > colTol) {
                return topRight ? (ca.x() > cb.x()) : (ca.x() < cb.x());
            }
            return ca.y() < cb.y();
        });
        return all;
    };

    QModelIndex target;
    if(key == Qt::Key_Home || key == Qt::Key_End) {
        const auto ordered = collectOrdered();
        target = (key == Qt::Key_Home) ? ordered.front() : ordered.back();
    }
    else if(key == Qt::Key_PageUp || key == Qt::Key_PageDown) {
        const int colTol = std::max(8, cfg.cellSize.width() / 2);
        int bestY = (key == Qt::Key_PageUp) ? std::numeric_limits<int>::max() : std::numeric_limits<int>::min();
        for(int r = 0; r < rowCount; ++r) {
            const QModelIndex idx = proxyModel_->index(r, 0);
            const QPoint c = listView_->visualRect(idx).center();
            if(std::abs(c.x() - curCenter.x()) <= colTol) {
                if((key == Qt::Key_PageUp && c.y() < bestY)
                   || (key == Qt::Key_PageDown && c.y() > bestY)) {
                    bestY = c.y();
                    target = idx;
                }
            }
        }
    }
    else {
        double bestScore = std::numeric_limits<double>::max();
        for(int r = 0; r < rowCount; ++r) {
            const QModelIndex idx = proxyModel_->index(r, 0);
            if(idx == curIdx) {
                continue;
            }
            const QPoint c = listView_->visualRect(idx).center();
            const int dx = c.x() - curCenter.x();
            const int dy = c.y() - curCenter.y();

            int primary = 0;
            int cross = 0;
            if(key == Qt::Key_Up && dy < -4) {
                primary = -dy;
                cross = std::abs(dx);
            }
            else if(key == Qt::Key_Down && dy > 4) {
                primary = dy;
                cross = std::abs(dx);
            }
            else if(key == Qt::Key_Left && dx < -4) {
                primary = -dx;
                cross = std::abs(dy);
            }
            else if(key == Qt::Key_Right && dx > 4) {
                primary = dx;
                cross = std::abs(dy);
            }
            else {
                continue;
            }

            const double score = static_cast<double>(primary) + 4.0 * static_cast<double>(cross);
            if(score < bestScore) {
                bestScore = score;
                target = idx;
            }
        }

        // For Up/Down at column boundaries, step to the adjacent item in anchor flow order.
        if(!target.isValid() && (key == Qt::Key_Up || key == Qt::Key_Down)) {
            const auto ordered = collectOrdered();
            const auto it = std::find(ordered.cbegin(), ordered.cend(), curIdx);
            if(it != ordered.cend()) {
                const auto posIdx = static_cast<size_t>(std::distance(ordered.cbegin(), it));
                if(key == Qt::Key_Down && posIdx + 1 < ordered.size()) {
                    target = ordered[posIdx + 1];
                }
                else if(key == Qt::Key_Up && posIdx > 0) {
                    target = ordered[posIdx - 1];
                }
            }
        }
    }

    if(!start.isValid() && target.isValid() && target != curIdx && selectionModel()) {
        if(modifiers & Qt::ControlModifier) {
            selectionModel()->setCurrentIndex(target, QItemSelectionModel::Current);
        }
        else if(modifiers & Qt::ShiftModifier) {
            selectionModel()->select(curIdx, QItemSelectionModel::Select);
            selectionModel()->setCurrentIndex(target, QItemSelectionModel::Select);
        }
        else {
            selectionModel()->setCurrentIndex(target, QItemSelectionModel::ClearAndSelect);
        }
    }
    return target;
}

bool DesktopWindow::event(QEvent* event) {
    switch(event->type()) {
    case QEvent::StyleChange:
    case QEvent::PaletteChange:
        enforceTransparency();
        if(event->type() == QEvent::StyleChange) {
            queueRelayout();
        }
        break;
    case QEvent::FontChange:
        syncDelegateItemSize();
        queueRelayout();
        break;
    default:
        break;
    }
    return DesktopView::event(event);
}

bool DesktopWindow::eventFilter(QObject* watched, QEvent* event) {
    if(watched == listView_) {
        switch(event->type()) {
        case QEvent::StyleChange:
        case QEvent::PaletteChange:
            enforceTransparency();
            if(event->type() == QEvent::StyleChange && model_) {
                queueRelayout();
            }
            break;
        case QEvent::FontChange:
            syncDelegateItemSize();
            if(model_) {
                queueRelayout();
            }
            break;
        case QEvent::FocusOut:
            cancelPendingLabelRename();
            break;
        case QEvent::KeyPress: {
            cancelPendingLabelRename();
            QToolTip::showText(QPoint(), QString());
            auto* keyEvent = static_cast<QKeyEvent*>(event);
            const int k = keyEvent->key();
            const bool editing = (delegate_ && delegate_->hasEditor());

            if(!editing && keyEvent->modifiers() == Qt::NoModifier) {
                const Settings& settings = static_cast<Application*>(qApp)->settings();
                if((k == Qt::Key_Return || k == Qt::Key_Enter)
                   && settings.returnKeyRenames()
                   && selectedIndexes().size() == 1) {
                    onRenameActivated();
                    return true;
                }
                if(k == Qt::Key_Space) {
                    if(hasSelection() || (quickLookDialog_ && quickLookDialog_->isVisible())) {
                        onQuickLookActivated();
                        return true;
                    }
                }
            }

            if(!editing
               && (k == Qt::Key_Down || k == Qt::Key_Up
                   || k == Qt::Key_Right || k == Qt::Key_Left
                   || k == Qt::Key_PageUp || k == Qt::Key_PageDown
                   || k == Qt::Key_Home || k == Qt::Key_End)) {
                navigateWithKey(k, keyEvent->modifiers());
                return true;
            }
            break;
        }
        default:
            break;
        }
    }
    else if(watched == listView_->viewport()) {
        switch(event->type()) {
        case QEvent::Paint:
            paintDropIndicator();
            break;
        case QEvent::MouseButtonPress: {
            auto* me = static_cast<QMouseEvent*>(event);
            const Settings& settings = static_cast<Application*>(qApp)->settings();
            const bool editing = (delegate_ && delegate_->hasEditor());
            if(me->button() == Qt::LeftButton
               && me->modifiers() == Qt::NoModifier
               && !editing
               && settings.clickLabelToRename()
               && delegate_) {
                const QPoint pt = me->position().toPoint();
                const QModelIndex idx = listView_->indexAt(pt);
                const QModelIndexList sel = selectedIndexes();
                if(idx.isValid()
                   && sel.size() == 1
                   && sel.constFirst() == idx
                   && !(proxyModel_ && volumeForFile(proxyModel_->fileInfoFromIndex(idx)).has_value())
                   && delegate_->isPointOnLabel(listView_->visualRect(idx), font(), idx, pt)) {
                    if(labelRenameTimer_) {
                        labelRenameTimer_->stop();
                    }
                    pendingRenameIndex_ = QPersistentModelIndex(idx);
                    labelPressPos_ = pt;
                    break;
                }
            }
            cancelPendingLabelRename();
            break;
        }
        case QEvent::MouseMove: {
            if(pendingRenameIndex_.isValid()) {
                auto* me = static_cast<QMouseEvent*>(event);
                if((me->position().toPoint() - labelPressPos_).manhattanLength() > QApplication::startDragDistance()) {
                    cancelPendingLabelRename();
                }
            }
            break;
        }
        case QEvent::MouseButtonRelease: {
            auto* me = static_cast<QMouseEvent*>(event);
            if(me->button() == Qt::LeftButton && pendingRenameIndex_.isValid() && delegate_) {
                const QPoint pt = me->position().toPoint();
                const QModelIndexList sel = selectedIndexes();
                if(sel.size() == 1
                   && sel.constFirst() == pendingRenameIndex_
                   && delegate_->isPointOnLabel(listView_->visualRect(pendingRenameIndex_), font(), pendingRenameIndex_, pt)) {
                    const int delay = std::max(320, QApplication::doubleClickInterval() + 40);
                    labelRenameTimer_->start(delay);
                    break;
                }
            }
            cancelPendingLabelRename();
            break;
        }
        case QEvent::MouseButtonDblClick:
        case QEvent::DragEnter:
        case QEvent::ContextMenu:
            cancelPendingLabelRename();
            break;
        case QEvent::Wheel:
            cancelPendingLabelRename();
            return true;
        case QEvent::DragLeave:
            dropRect_ = QRect();
            listView_->viewport()->update();
            break;
        case QEvent::ToolTip:
            if(static_cast<Application*>(qApp)->settings().desktopNoTooltip()) {
                return true;
            }
            break;
        default:
            break;
        }
    }
    return Fm::FolderView::eventFilter(watched, event);
}

void DesktopWindow::childDragMoveEvent(QDragMoveEvent* e) {
    const LayoutConfig cfg = buildLayoutConfig(getDesktopScreen());
    bool isTrash = false;
    const QRect oldDropRect = dropRect_;
    dropRect_ = QRect();

    const QModelIndex dropIndex = indexForPos(&isTrash, e->position().toPoint(), cfg);
    if(dropIndex.isValid()) {
        bool dragOnSelf = false;
        if(e->source() == listView_ && e->modifiers() == Qt::NoModifier) {
            const QModelIndex curIdx = listView_->currentIndex();
            dragOnSelf = (curIdx.isValid() && curIdx == dropIndex);
        }
        if(!dragOnSelf) {
            if(isTrash) {
                dropRect_ = listView_->rectForIndex(dropIndex);
            }
            else if(dropIndex.model()) {
                const QVariant data = dropIndex.model()->data(dropIndex, Fm::FolderModel::Role::FileInfoRole);
                const auto info = data.value<std::shared_ptr<const Fm::FileInfo>>();
                if(info && (info->isDir() || volumeForFile(info).has_value())) {
                    dropRect_ = listView_->rectForIndex(dropIndex);
                }
            }
        }
    }

    if(oldDropRect != dropRect_) {
        listView_->viewport()->update();
    }
}

void DesktopWindow::paintDropIndicator() {
    if(dropRect_.isNull()) {
        return;
    }
    QPainter painter(listView_->viewport());
    QStyleOption opt;
    opt.initFrom(listView_->viewport());
    opt.rect = dropRect_;
    style()->drawPrimitive(QStyle::PE_IndicatorItemViewItemDrop, &opt, &painter, listView_);
}

void DesktopWindow::childDropEvent(QDropEvent* e) {
    const LayoutConfig cfg = buildLayoutConfig(getDesktopScreen());
    const QMimeData* mimeData = e->mimeData();
    const QModelIndex curIdx = listView_->currentIndex();
    bool moveItem = false;

    if(e->source() == listView_ && e->modifiers() == Qt::NoModifier) {
        if(mimeData->hasFormat(QStringLiteral("application/x-qabstractitemmodeldatalist"))) {
            bool isTrash = false;
            const QModelIndex dropIndex = indexForPos(&isTrash, e->position().toPoint(), cfg);
            if(dropIndex.isValid() && curIdx.isValid() && curIdx != dropIndex) {
                if(auto file = proxyModel_->fileInfoFromIndex(dropIndex)) {
                    if(!file->isDir()) {
                        if(isTrash) {
                            const auto selFiles = selectedFiles();
                            Fm::FilePathList trashPaths;
                            QStringList ejectUris;
                            for(const auto& item : selFiles) {
                                if(!item) {
                                    continue;
                                }
                                if(const auto draggedVol = volumeForFile(item); draggedVol.has_value()) {
                                    if(draggedVol->canEject || draggedVol->canUnmount) {
                                        ejectUris.append(draggedVol->rootUri);
                                    }
                                }
                                else {
                                    trashPaths.push_back(item->path());
                                }
                            }
                            if(!trashPaths.empty() || !ejectUris.isEmpty()) {
                                e->accept();
                                auto* app = static_cast<Application*>(qApp);
                                if(!trashPaths.empty()) {
                                    Fm::FileOperation::trashFiles(trashPaths, app->settings().confirmTrash(), this);
                                }
                                for(const QString& uri : std::as_const(ejectUris)) {
                                    app->volumeSource().ejectOrUnmount(uri, this);
                                }
                                QTimer::singleShot(0, listView_, [this] {
                                    dropRect_ = QRect();
                                    listView_->viewport()->update();
                                });
                                return;
                            }
                        }
                        if(const auto vol = volumeForFile(file); vol.has_value()) {
                            const auto selFiles = selectedFiles();
                            Fm::FilePathList paths;
                            paths.reserve(selFiles.size());
                            for(const auto& item : selFiles) {
                                if(item && !volumeForFile(item).has_value()) {
                                    paths.push_back(item->path());
                                }
                            }
                            if(!paths.empty()) {
                                e->accept();
                                handleDropOntoVolume(*vol, paths, e->modifiers());
                                QTimer::singleShot(0, listView_, [this] {
                                    dropRect_ = QRect();
                                    listView_->viewport()->update();
                                });
                                return;
                            }
                        }
                        moveItem = true;
                    }
                }
            }
            else {
                moveItem = true;
            }
        }
    }

    if(moveItem) {
        e->accept();
        dropRect_ = QRect();
        if(cfg.arrangeMode == ArrangeMode::KeepSorted) {
            queueRelayout();
            return;
        }

        const QPoint dropPos = e->position().toPoint();
        if(curIdx.isValid() && !cfg.workArea.isEmpty()) {
            const QPoint curPoint = listView_->visualRect(curIdx).topLeft();
            QModelIndexList selected = selectedIndexes();
            bool reachedLastCell = false;
            QPoint nextPos = dropPos;

            std::set<std::string> pinnedFiles;
            if(trashMonitor_) {
                pinnedFiles.insert("trash-can.desktop");
            }
            std::set<std::string> draggedFiles;
            for(const QModelIndex& idx : std::as_const(selected)) {
                if(auto selFile = proxyModel_->fileInfoFromIndex(idx)) {
                    draggedFiles.insert(selFile->name());
                }
            }

            if(auto primaryFile = proxyModel_->fileInfoFromIndex(curIdx)) {
                QPoint pos = dropPos - QPoint(cfg.cellSize.width() / 2, cfg.cellSize.height() / 2);
                draggedFiles.erase(primaryFile->name());
                reachedLastCell = IconLayoutEngine::placeStickyItem(
                    cfg, primaryFile->name(), pos, customItemPos_, reachedLastCell, pinnedFiles, draggedFiles);
                nextPos = pos;
                pinnedFiles.insert(primaryFile->name());
            }

            const bool topRight = (cfg.anchor == LayoutAnchor::TopRight);
            std::sort(selected.begin(), selected.end(), [this, topRight](const QModelIndex& a, const QModelIndex& b) {
                const QPoint pa = listView_->visualRect(a).topLeft();
                const QPoint pb = listView_->visualRect(b).topLeft();
                if(pa.x() != pb.x()) {
                    return topRight ? (pa.x() > pb.x()) : (pa.x() < pb.x());
                }
                return pa.y() < pb.y();
            });

            for(const QModelIndex& idx : std::as_const(selected)) {
                if(idx == curIdx) {
                    continue;
                }
                auto file = proxyModel_->fileInfoFromIndex(idx);
                if(!file) {
                    continue;
                }
                QPoint itemDropPos = dropPos
                                     - QPoint(cfg.cellSize.width() / 2, cfg.cellSize.height() / 2)
                                     + (listView_->visualRect(idx).topLeft() - curPoint);
                if(!cfg.workArea.contains(itemDropPos) && cfg.arrangeMode != ArrangeMode::Free) {
                    itemDropPos = nextPos;
                }
                draggedFiles.erase(file->name());
                reachedLastCell = IconLayoutEngine::placeStickyItem(
                    cfg, file->name(), itemDropPos, customItemPos_, reachedLastCell, pinnedFiles, draggedFiles);
                nextPos = itemDropPos;
                pinnedFiles.insert(file->name());
            }
        }
        storeCustomPos();
        queueRelayout();
        return;
    }

    // External drag or drop onto folder/Trash/Volume.
    bool isTrash = false;
    const QModelIndex dropIndex = indexForPos(&isTrash, e->position().toPoint(), cfg);
    if(dropIndex.isValid() && mimeData->hasUrls()) {
        if(auto targetFile = proxyModel_->fileInfoFromIndex(dropIndex)) {
            if(const auto vol = volumeForFile(targetFile); vol.has_value()) {
                Fm::FilePathList paths;
                const QString targetShortcutUri = QString::fromUtf8(targetFile->path().uri().get());
                const QList<QUrl> urls = mimeData->urls();
                for(const QUrl& url : urls) {
                    const QString uri = url.toString();
                    if(!uri.isEmpty() && uri != targetShortcutUri
                       && !VolumeClassifier::isVolumeShortcutFileName(url.fileName())) {
                        paths.push_back(Fm::FilePath::fromUri(uri.toUtf8().constData()));
                    }
                }
                if(!paths.empty()) {
                    e->accept();
                    handleDropOntoVolume(*vol, paths, e->modifiers());
                    QTimer::singleShot(0, listView_, [this] {
                        dropRect_ = QRect();
                        listView_->viewport()->update();
                    });
                    return;
                }
            }
        }
    }
    if(dropIndex.isValid() && isTrash && mimeData->hasUrls()) {
        Fm::FilePathList paths;
        const QList<QUrl> urls = mimeData->urls();
        for(const QUrl& url : urls) {
            const QString uri = url.toString();
            if(!uri.isEmpty()) {
                paths.push_back(Fm::FilePath::fromUri(uri.toUtf8().constData()));
            }
        }
        if(!paths.empty()) {
            e->accept();
            const Settings& s = static_cast<Application*>(qApp)->settings();
            Fm::FileOperation::trashFiles(paths, s.confirmTrash(), this);
            QTimer::singleShot(0, listView_, [this] {
                dropRect_ = QRect();
                listView_->viewport()->update();
            });
            return;
        }
    }

    // Snapshot positions before delegating external drop; finalized in onDecidingDrop().
    storeCustomPos(false);
    Fm::FolderView::childDropEvent(e);

    dropRect_ = QRect();
    listView_->viewport()->update();

    if(dropIndex.isValid()) {
        if(auto file = proxyModel_->fileInfoFromIndex(dropIndex); file && file->isDir()) {
            return;
        }
    }

    if(cfg.arrangeMode != ArrangeMode::KeepSorted && !cfg.workArea.isEmpty() && mimeData->hasUrls()) {
        const QString desktopDir = XdgDir::readDesktopDir() + QLatin1Char('/');
        QPoint dropPos = e->position().toPoint() - QPoint(cfg.cellSize.width() / 2, cfg.cellSize.height() / 2);
        bool reachedLastCell = false;
        std::set<std::string> pinnedFiles;
        if(trashMonitor_) {
            pinnedFiles.insert("trash-can.desktop");
        }
        const QList<QUrl> urls = mimeData->urls();
        for(const QUrl& url : urls) {
            const QString name = url.fileName();
            if(!name.isEmpty() && !QFile::exists(desktopDir + name)) {
                const std::string key = name.toStdString();
                reachedLastCell = IconLayoutEngine::placeStickyItem(
                    cfg, key, dropPos, customItemPos_, reachedLastCell, pinnedFiles);
                pinnedFiles.insert(key);
            }
        }
    }
}

void DesktopWindow::onDecidingDrop(bool accepted) {
    if(accepted) {
        storeCustomPos();
    }
    else {
        customItemPos_ = customPosStorage_;
    }
}

QModelIndex DesktopWindow::indexForPos(bool* isTrash, const QPoint& pos, const LayoutConfig& layoutCfg) const {
    if(isTrash) {
        *isTrash = false;
    }
    if(layoutCfg.workArea.isEmpty()) {
        return QModelIndex();
    }

    // Treat the entire grid cell containing the Trash icon as a valid drop target.
    const QPoint snapped = IconLayoutEngine::alignToGrid(
        layoutCfg,
        pos - QPoint(layoutCfg.cellSize.width() / 2, layoutCfg.cellSize.height() / 2));
    const QPoint probe(
        snapped.x() + layoutCfg.cellSize.width() / 2,
        snapped.y() + listView_->spacing() / 2 + getMargins().height() + 1);
    const QModelIndex cellIdx = listView_->indexAt(probe);
    if(cellIdx.isValid() && cellIdx.model()) {
        const QVariant data = cellIdx.model()->data(cellIdx, Fm::FolderModel::Role::FileInfoRole);
        const auto info = data.value<std::shared_ptr<const Fm::FileInfo>>();
        if(isTrashCan(info)) {
            if(isTrash) {
                *isTrash = true;
            }
            return cellIdx;
        }
    }

    return listView_->indexAt(pos);
}

void DesktopWindow::closeEvent(QCloseEvent* event) {
    saveItemPositions();
    DesktopView::closeEvent(event);
}

void DesktopWindow::paintEvent(QPaintEvent* event) {
    // Clear the backing store with full alpha transparency so the underlying
    // Noctalia wallpaper surface passes straight through without leaving drag trails.
    QPainter painter(this);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(event->rect(), Qt::transparent);
}

void DesktopWindow::showEvent(QShowEvent* event) {
    DesktopView::showEvent(event);
    DesktopSurface::disableBlurBehind(this);
    refreshNoctaliaWidgets();
    if(!inputHoleRects_.isEmpty() || hasAppliedInputRegion_) {
        // Re-apply once QtWayland completes initial layer-surface configure.
        QTimer::singleShot(0, this, [this] { syncInputRegion(true); });
    }
}

QScreen* DesktopWindow::getDesktopScreen() const {
    const auto allScreens = qApp->screens();
    if(!screenName_.isEmpty()) {
        for(QScreen* scr : allScreens) {
            if(scr->name() == screenName_) {
                return scr;
            }
        }
    }
    if(screenIndex_ >= 0 && screenIndex_ < allScreens.size()) {
        return allScreens.at(screenIndex_);
    }
    if(windowHandle() && windowHandle()->screen()) {
        return windowHandle()->screen();
    }
    return qApp->primaryScreen();
}

} // namespace NoctaliaDesktop
