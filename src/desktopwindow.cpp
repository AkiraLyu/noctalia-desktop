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
#include "phase5core.h"
#include "quicklookdialog.h"
#include "settings.h"
#include "shellbridge.h"
#include "stackproxymodel.h"
#include "surface.h"
#include "widgettracker.h"
#include "xdgdir.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QCollator>
#include <QContextMenuEvent>
#include <QDir>
#include <QDrag>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QHelpEvent>
#include <QHideEvent>
#include <QIcon>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPointer>
#include <QProcess>
#include <QResizeEvent>
#include <QRubberBand>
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
#include <memory>
#include <set>
#include <unordered_set>
#include <utility>
#include <vector>

#include <libfm-qt6/core/fileinfo.h>
#include <libfm-qt6/core/fileinfojob.h>
#include <libfm-qt6/core/mimetype.h>
#include <libfm-qt6/core/templates.h>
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

struct SystemShortcut {
    const char* fileName;
    const char* marker;
    const char* fixedUri;

    QString uri() const {
        return fixedUri ? QString::fromLatin1(fixedUri) : QString::fromUtf8(Fm::FilePath::homeDir().uri().get());
    }
};

constexpr SystemShortcut kTrashShortcut{"trash-can.desktop", "trash", "trash:///"};
constexpr SystemShortcut kHomeShortcut{"user-home.desktop", "home", nullptr};
constexpr SystemShortcut kComputerShortcut{"computer.desktop", "computer", "computer:///"};
constexpr SystemShortcut kNetworkShortcut{"network.desktop", "network", "network:///"};

constexpr const char* kBuiltinCreateActionProp = "_noctalia_builtin_create_action";
constexpr const char* kRawTemplateTextProp = "_noctalia_raw_template_text";
constexpr const char* kShortTemplateTextProp = "_noctalia_short_template_text";
constexpr const char* kTemplateHooksInstalledProp = "_noctalia_template_hooks_installed";

void shortenCreateMenuTemplateLabels(QMenu* createSub) {
    if(!createSub) {
        return;
    }
    QHash<QString, QString> knownDisplayByRaw;
    if(const auto templates = Fm::Templates::globalInstance()) {
        templates->forEachItem([&knownDisplayByRaw](const std::shared_ptr<const Fm::TemplateItem>& item) {
            if(!item) {
                return;
            }
            const QString display = item->displayName();
            if(display.isEmpty()) {
                return;
            }
            knownDisplayByRaw.insert(display, display);
            if(const auto mt = item->mimeType(); mt && mt->desc() && mt->desc()[0] != '\0') {
                const QString full = QStringLiteral("%1 (%2)").arg(display, QString::fromUtf8(mt->desc()));
                knownDisplayByRaw.insert(full, display);
            }
        });
    }

    QVector<QAction*> templateActions;
    QStringList rawLabels;
    const QList<QAction*> actions = createSub->actions();
    for(QAction* act : actions) {
        if(!act || act->isSeparator() || act->property(kBuiltinCreateActionProp).toBool()) {
            continue;
        }
        QString raw = act->text();
        const QVariant savedRaw = act->property(kRawTemplateTextProp);
        const QVariant savedShort = act->property(kShortTemplateTextProp);
        if(savedRaw.isValid() && savedShort.isValid() && raw == savedShort.toString()) {
            raw = savedRaw.toString();
        }
        else {
            act->setProperty(kRawTemplateTextProp, raw);
        }
        templateActions.append(act);
        rawLabels.append(raw);
    }

    if(templateActions.isEmpty()) {
        return;
    }

    const QStringList shortened = TemplateLabelUtils::formatMenuLabels(rawLabels, knownDisplayByRaw);
    for(qsizetype i = 0; i < templateActions.size(); ++i) {
        QAction* act = templateActions.at(i);
        const QString& label = shortened.at(i);
        const QString& raw = rawLabels.at(i);
        act->setProperty(kShortTemplateTextProp, label);
        if(act->text() != label) {
            act->setText(label);
        }
        act->setToolTip(label != raw ? raw : QString());
    }
}

void installCreateMenuTemplateFormatter(QMenu* createSub) {
    if(!createSub) {
        return;
    }
    createSub->setToolTipsVisible(true);
    shortenCreateMenuTemplateLabels(createSub);
    if(createSub->property(kTemplateHooksInstalledProp).toBool()) {
        return;
    }
    createSub->setProperty(kTemplateHooksInstalledProp, true);

    QPointer<QMenu> safeSub(createSub);
    auto refreshNow = [safeSub] {
        if(safeSub) {
            shortenCreateMenuTemplateLabels(safeSub.data());
        }
    };

    QObject::connect(createSub, &QMenu::aboutToShow, createSub, refreshNow);
    // Fm::CreateNewMenu connects its slots inside its constructor before prepareFolderMenu()
    // runs, and Qt invokes direct slots in connection order. Running synchronously right after
    // CreateNewMenu avoids a 1-frame wide-menu flash and skips metatype registration.
    if(const auto templates = Fm::Templates::globalInstance()) {
        QObject::connect(templates.get(), &Fm::Templates::itemAdded, createSub, [refreshNow](const auto&) {
            refreshNow();
        });
        QObject::connect(templates.get(), &Fm::Templates::itemChanged, createSub, [refreshNow](const auto&, const auto&) {
            refreshNow();
        });
        QObject::connect(templates.get(), &Fm::Templates::itemRemoved, createSub, [refreshNow](const auto&) {
            refreshNow();
        });
    }
}
constexpr const char* kInternalDragMimeType = "application/x-noctalia-desktop-internal-drag";
constexpr int kPositionSaveDebounceMs = 1000;
constexpr int kTrashUpdateDebounceMs = 250;
constexpr int kDirtyPadPx = 6;
constexpr int kMaxFullDragPixmapExtent = 560;
constexpr int kMaxFullDragPixmapItems = 12;

Qt::DropAction fileDropAction(const QDropEvent& event, FileDropTarget target) {
    return NoctaliaDesktop::fileDropAction(target, event.possibleActions(), event.dropAction(), event.modifiers());
}

void respondToDrop(QDropEvent* event, Qt::DropAction action) {
    event->setDropAction(action);
    event->setAccepted(action != Qt::IgnoreAction);
}

Qt::DropAction moveDropAction(const QDropEvent& event) {
    return event.possibleActions().testFlag(Qt::MoveAction) ? Qt::MoveAction : Qt::IgnoreAction;
}

using KeyFilePtr = std::unique_ptr<GKeyFile, decltype(&g_key_file_unref)>;

KeyFilePtr loadDesktopEntry(const char* filePath) {
    KeyFilePtr entry{g_key_file_new(), &g_key_file_unref};
    if(!g_key_file_load_from_file(entry.get(), filePath, G_KEY_FILE_NONE, nullptr)) {
        entry.reset();
    }
    return entry;
}

QString desktopEntryValue(GKeyFile* entry, const char* key) {
    const Fm::CStrPtr value{g_key_file_get_string(entry, G_KEY_FILE_DESKTOP_GROUP, key, nullptr)};
    return QString::fromUtf8(value.get());
}

bool matchesManagedLink(
    const Fm::FileInfoPtr& file,
    const char* markerKey,
    const QString& marker,
    const QString& uri) {
    if(!file || !file->isDesktopEntry() || !file->isShortcut() || file->isSymlink()
       || file->target() != uri.toStdString()) {
        return false;
    }
    const auto path = file->path().localPath();
    if(!path) {
        return false;
    }
    const auto entry = loadDesktopEntry(path.get());
    return entry
           && desktopEntryValue(entry.get(), G_KEY_FILE_DESKTOP_KEY_TYPE) == QLatin1String(G_KEY_FILE_DESKTOP_TYPE_LINK)
           && !g_key_file_has_key(entry.get(), G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC, nullptr)
           && desktopEntryValue(entry.get(), markerKey) == marker
           && desktopEntryValue(entry.get(), G_KEY_FILE_DESKTOP_KEY_URL) == uri;
}

void writeSystemShortcut(const SystemShortcut& shortcut, const QString& displayName, const char* iconName) {
    KeyFilePtr entry{g_key_file_new(), &g_key_file_unref};
    g_key_file_set_string(entry.get(), G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_TYPE, G_KEY_FILE_DESKTOP_TYPE_LINK);
    g_key_file_set_string(entry.get(), G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_URL, shortcut.uri().toUtf8().constData());
    g_key_file_set_string(entry.get(), G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_ICON, iconName);
    g_key_file_set_string(entry.get(), G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, displayName.toUtf8().constData());
    g_key_file_set_string(entry.get(), G_KEY_FILE_DESKTOP_GROUP, kShortcutMarkerKey, shortcut.marker);

    const QString path = XdgDir::readDesktopDir() + QLatin1Char('/') + QLatin1String(shortcut.fileName);
    g_key_file_save_to_file(entry.get(), path.toUtf8().constData(), nullptr);
}

bool readTrashIconIsEmpty(const std::shared_ptr<const Fm::FileInfo>& file) {
    if(!file) {
        return false;
    }
    const auto local = file->path().localPath();
    if(!local) {
        return false;
    }
    const auto entry = loadDesktopEntry(local.get());
    return entry && desktopEntryValue(entry.get(), G_KEY_FILE_DESKTOP_KEY_ICON) == QLatin1String("user-trash");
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

QIcon makeColorDotIcon(const QColor& color) {
    constexpr int kLogicalSize = 14;
    constexpr int kScale = 2;
    QPixmap pm(kLogicalSize * kScale, kLogicalSize * kScale);
    pm.setDevicePixelRatio(kScale);
    pm.fill(Qt::transparent);

    QPainter painter(&pm);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF dot(2.0, 2.0, kLogicalSize - 4.0, kLogicalSize - 4.0);
    painter.setBrush(color);
    painter.setPen(QPen(QColor(0, 0, 0, 72), 0.9));
    painter.drawEllipse(dot);
    painter.end();
    return QIcon(pm);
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
      fileLauncher_([this](const Fm::FileInfoPtr& file) {
          if(const auto volume = volumeForFile(file)) {
              return matchesManagedLink(file, VolumeClassifier::kVolumeMarkerKey, volume->rootUri, volume->rootUri);
          }
          return isManagedShortcut(file);
      }),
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
      hasPaintedFrame_(false),
      inputRegionCommitPending_(false),
      inputRegionSyncScheduled_(false),
      pendingForceInputRegion_(false),
      customItemPos_(),
      customPosStorage_(),
      itemZOrder_(),
      positionsDirty_(false),
      relayoutTimer_(nullptr),
      selectionTimer_(nullptr),
      positionSaveTimer_(nullptr),
      trashUpdateTimer_(nullptr),
      labelRenameTimer_(nullptr),
      springLoadTimer_(nullptr),
      springPulseTimer_(nullptr),
      trashMonitor_(nullptr),
      expandedStackVisuals_(),
      hoveredStackHeaderKey_(),
      pressedStackHeaderKey_(),
      pendingExpandStackKey_(),
      stackPressPos_(),
      dragGrabOffset_(),
      hasDragGrabOffset_(false),
      freeVisualOrderCache_(),
      freeVisualOrderDirty_(true),
      freeDraggedNames_(),
      hoveredFreeIndex_(),
      freeDragCandidateIndex_(),
      freePressPos_(),
      freePressModifiers_(Qt::NoModifier),
      freeDeferSingleSelect_(false),
      freeMarqueeActive_(false),
      freeMarqueeRect_(),
      freeMarqueeBaseSelection_(),
      pendingRenameIndex_(),
      labelPressPos_(),
      pendingNewFolderRename_(),
      pendingNewFolderTimer_(),
      pendingExternalDropNames_(),
      springLoadTargetIndex_(),
      springLoadedThisHover_(false),
      springPulseOn_(false),
      dragStartInputSerial_(0),
      dropRect_() {

    setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_DeleteOnClose, false);

    const QString titleSuffix = screenName_.isEmpty() ? QString::number(screenIndex_) : screenName_;
    setWindowTitle(QStringLiteral("noctalia-desktop-") + titleSuffix);

    fileLauncher_.setSourceWidget(this);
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

    springLoadTimer_ = new QTimer(this);
    springLoadTimer_->setSingleShot(true);
    connect(springLoadTimer_, &QTimer::timeout, this, &DesktopWindow::onSpringLoadTimeout);

    springPulseTimer_ = new QTimer(this);
    springPulseTimer_->setSingleShot(true);
    connect(springPulseTimer_, &QTimer::timeout, this, &DesktopWindow::onSpringPulseTimeout);

    loadItemPositions();

    const Settings& settings = static_cast<Application*>(qApp)->settings();
    setShadowHidden(settings.shadowHidden());

    proxyModel_ = new DesktopStackProxyModel();
    proxyModel_->setSpecialClassifier([this](const std::shared_ptr<const Fm::FileInfo>& info) {
        return ItemSpecialFlags{isManagedShortcut(info), volumeForFile(info).has_value()};
    });
    proxyModel_->setVisibilityFilter([this](const std::shared_ptr<const Fm::FileInfo>& info) {
        if(!info) {
            return true;
        }
        const auto* app = static_cast<Application*>(qApp);
        if(!app) {
            return true;
        }
        return app->screenAssignments().isVisibleOnScreen(
            QString::fromStdString(info->name()),
            screenName_,
            app->primaryScreenName(),
            app->connectedScreenNames(),
            app->settings().multiScreenPolicy());
    });
    proxyModel_->setShowThumbnails(settings.showThumbnails());
    proxyModel_->setBackupAsHidden(settings.backupAsHidden());
    proxyModel_->setShowHidden(settings.desktopShowHidden());
    proxyModel_->sort(settings.desktopSortColumn(), settings.desktopSortOrder());
    proxyModel_->setFolderFirst(settings.desktopSortFolderFirst());
    proxyModel_->setHiddenLast(settings.desktopSortHiddenLast());
    proxyModel_->setGroupBy(settings.stackGroupBy());
    proxyModel_->setStacksEnabled(settings.useStacks());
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
    connect(proxyModel_, &DesktopStackProxyModel::stacksChanged, this, [this] {
        invalidateFreeVisualOrder();
        queueRelayout(10);
    });
    connect(proxyModel_, &QAbstractItemModel::modelReset, this, [this] {
        invalidateFreeVisualOrder();
        if(delegate_) {
            delegate_->invalidateIconCaches();
        }
    });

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
    cancelSpringLoad();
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

void DesktopWindow::onDesktopSelectionChanged(
    const QItemSelection& selected,
    const QItemSelection& deselected) {
    cancelPendingLabelRename();
    invalidateFreeVisualOrder();

    if(isFreePlacementActive() && listView_ && listView_->viewport()) {
        // Repaint only the affected item rectangles so selected icons immediately float
        // on top and deselected icons drop back to their base z-order without a full-screen redraw.
        QModelIndexList dirtyIndexes = selected.indexes();
        dirtyIndexes.append(deselected.indexes());
        updateViewportForIndexes(dirtyIndexes);
    }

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
    addActionShortcut(QStringLiteral("actionNewFolderWithSelection"), &DesktopWindow::onNewFolderWithSelectionActivated);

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

void DesktopWindow::refreshNoctaliaWidgets(bool allowInputCommit) {
    auto* app = static_cast<Application*>(qApp);
    if(!app) {
        return;
    }
    const Settings& settings = app->settings();
    const WidgetTracker& tracker = app->widgetTracker();
    QScreen* scr = getDesktopScreen();
    const bool isPrimary = (!scr || scr == qApp->primaryScreen());
    const QSize surfaceSize = !size().isEmpty()
                                  ? size()
                                  : (scr ? scr->geometry().size() : QSize());
    // Noctalia places desktop widgets with exclusive_zone = -1 (full logical output space).
    // Project against QScreen's logical output size rather than our usable-area surface size
    // so enabling a bar/dock exclusive zone does not shift or rescale widget hole coordinates.
    const QSize outputLogicalSize = (scr && !scr->geometry().size().isEmpty() && app->underWayland())
                                        ? scr->geometry().size()
                                        : surfaceSize;
    const QPoint surfaceOrigin = (scr && settings.respectExclusiveZones())
                                     ? (scr->availableGeometry().topLeft() - scr->geometry().topLeft())
                                     : QPoint(0, 0);

    QVector<QRect> nextExclusions;
    if(settings.avoidNoctaliaWidgets()) {
        nextExclusions = tracker.layoutExclusionRects(
            screenName_,
            isPrimary,
            outputLogicalSize,
            settings.widgetAvoidancePadding(),
            surfaceOrigin,
            surfaceSize);
    }
    else {
        const int pad = std::max(0, settings.widgetAvoidancePadding());
        const QRect bounds(QPoint(0, 0), surfaceSize);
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
        inputHoleRects_ = tracker.inputHoleRects(
            screenName_, isPrimary, outputLogicalSize, surfaceOrigin, surfaceSize);
    }
    else {
        inputHoleRects_.clear();
    }
    syncInputRegion(false, allowInputCommit);
}

void DesktopWindow::refreshScreenOwnership() {
    cancelPendingLabelRename();
    cancelSpringLoad();
    if(proxyModel_) {
        proxyModel_->refreshVisibilityFilter();
    }
    invalidateFreeVisualOrder();
    queueRelayout(20);
}

void DesktopWindow::refreshTagsForFiles(const QStringList& fileNames) {
    if(delegate_) {
        if(fileNames.isEmpty()) {
            delegate_->invalidateTagCacheForFile(QString());
        }
        else {
            for(const QString& name : fileNames) {
                delegate_->invalidateTagCacheForFile(name);
            }
        }
    }
    if(proxyModel_ && proxyModel_->stacksEnabled() && proxyModel_->groupBy() == StackGroupBy::Tags) {
        proxyModel_->rebuildStacks();
        queueRelayout(10);
        return;
    }
    if(!proxyModel_ || !listView_ || !listView_->viewport()) {
        return;
    }
    if(fileNames.isEmpty()) {
        listView_->viewport()->update();
        return;
    }
    const QSet<QString> targetSet(fileNames.cbegin(), fileNames.cend());
    QModelIndexList dirty;
    const int rows = proxyModel_->rowCount();
    for(int r = 0; r < rows; ++r) {
        const QModelIndex idx = proxyModel_->index(r, 0);
        const auto info = proxyModel_->fileInfoFromIndex(idx);
        if(info && targetSet.contains(QString::fromStdString(info->name()))) {
            dirty.append(idx);
        }
    }
    updateViewportForIndexes(dirty);
}

void DesktopWindow::removeCustomPositionsForFiles(const QStringList& fileNames) {
    bool changed = false;
    for(const QString& name : fileNames) {
        const std::string key = name.toStdString();
        if(customItemPos_.erase(key) > 0) {
            changed = true;
        }
        if(customPosStorage_.erase(key) > 0) {
            changed = true;
        }
        if(itemZOrder_.erase(key) > 0) {
            changed = true;
        }
    }
    if(changed) {
        invalidateFreeVisualOrder();
        storeCustomPos();
    }
}

void DesktopWindow::scheduleInputRegionSync(bool force) {
    if(force) {
        pendingForceInputRegion_ = true;
    }
    if(inputRegionSyncScheduled_) {
        return;
    }
    inputRegionSyncScheduled_ = true;
    QTimer::singleShot(0, this, [this] {
        inputRegionSyncScheduled_ = false;
        const bool doForce = pendingForceInputRegion_;
        pendingForceInputRegion_ = false;
        syncInputRegion(doForce, true);
    });
}

void DesktopWindow::syncInputRegion(bool force, bool allowCommit) {
    auto* app = static_cast<Application*>(qApp);
    if(!app || !app->underWayland() || !DesktopSurface::supportsInputRegionPassthrough()) {
        return;
    }
    if(!isVisible() || size().isEmpty()) {
        return;
    }
    QWindow* win = windowHandle();
    if(!win || (!hasPaintedFrame_ && !win->isExposed())) {
        // Avoid touching or committing wl_surface before get_layer_surface / initial configure;
        // the first paintEvent() stages the region atomically alongside Qt's initial buffer commit.
        return;
    }

    const bool shouldCommit = allowCommit && hasPaintedFrame_;

    if(inputHoleRects_.isEmpty()) {
        if(!hasAppliedInputRegion_) {
            if(shouldCommit && inputRegionCommitPending_) {
                if(DesktopSurface::setInputHoleRects(this, {}, true)) {
                    inputRegionCommitPending_ = false;
                }
            }
            return;
        }
        if(DesktopSurface::setInputHoleRects(this, {}, shouldCommit)) {
            lastAppliedInputHoles_.clear();
            lastAppliedInputSize_ = QSize();
            hasAppliedInputRegion_ = false;
            inputRegionCommitPending_ = !shouldCommit;
            if(inputRegionCommitPending_) {
                scheduleInputRegionSync(false);
            }
        }
        return;
    }
    if(!force && hasAppliedInputRegion_
       && lastAppliedInputHoles_ == inputHoleRects_
       && lastAppliedInputSize_ == size()) {
        if(shouldCommit && inputRegionCommitPending_) {
            if(DesktopSurface::setInputHoleRects(this, inputHoleRects_, true)) {
                inputRegionCommitPending_ = false;
            }
        }
        return;
    }
    if(DesktopSurface::setInputHoleRects(this, inputHoleRects_, shouldCommit)) {
        lastAppliedInputHoles_ = inputHoleRects_;
        lastAppliedInputSize_ = size();
        hasAppliedInputRegion_ = true;
        inputRegionCommitPending_ = !shouldCommit;
        if(inputRegionCommitPending_) {
            scheduleInputRegionSync(false);
        }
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

    if(delegate_) {
        delegate_->invalidateIconCaches();
    }
    invalidateFreeVisualOrder();

    const QByteArray localBytes = desktopDir.toUtf8();
    const auto path = Fm::FilePath::fromLocalPath(localBytes.constData());
    model_ = new Fm::FolderModel();
    model_->setFolder(Fm::Folder::fromPath(path));
    model_->setShowFullName(false);
    folder_ = model_->folder();

    connect(model_, &Fm::FolderModel::thumbnailLoaded, this, [this](const QModelIndex& srcIdx, int) {
        if(!delegate_ || !model_ || !srcIdx.isValid()) {
            return;
        }
        if(const auto info = model_->fileInfoFromIndex(srcIdx)) {
            delegate_->invalidateIconCacheForFile(QString::fromStdString(info->name()));
        }
    });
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
        proxyModel_->setGroupBy(settings.stackGroupBy());
        proxyModel_->setStacksEnabled(settings.useStacks());
        proxyModel_->refreshVisibilityFilter();
    }

    if(!settings.springLoadedFolders()) {
        cancelSpringLoad();
    }

    const bool freeMovement = (!settings.useStacks() && settings.arrangeMode() == ArrangeMode::Free);
    listView_->setMovement(freeMovement ? QListView::Free : QListView::Snap);
    if(!freeMovement) {
        resetFreeInteractionState();
    }

    fileLauncher_.setQuickExec(settings.quickExec());
    fileLauncher_.setFileManagerOverride(settings.fileManager());

    setDesktopFolder();
    setFont(settings.desktopFont());
    setForeground(settings.desktopFgColor());
    setShadow(settings.desktopShadowColor());
    if(delegate_) {
        delegate_->setMaxTextLines(settings.maxLabelLines());
        delegate_->setLabelBackdropStyle(settings.labelBackdropStyle());
        delegate_->setHaloRadius(settings.labelHaloRadius());
        delegate_->setHaloStrength(settings.labelHaloStrength());
        delegate_->setShowUntrustedBadge(settings.showUntrustedBadge());
        delegate_->setShowSymlinkBadge(settings.showSymlinkBadge());
        delegate_->setShowTagDots(settings.showTagDots());
        delegate_->setDimHiddenFiles(settings.shadowHidden());
        delegate_->setTheme(static_cast<Application*>(qApp)->theme());
        delegate_->invalidateIconCaches();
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
            scheduleRemove(QLatin1String(kTrashShortcut.fileName));
        }
    }

    if(ds.contains(QLatin1String("Home"))) {
        createHomeShortcut();
    }
    else if(allowShortcutRemoval) {
        scheduleRemove(QLatin1String(kHomeShortcut.fileName));
    }

    if(ds.contains(QLatin1String("Computer"))) {
        createComputerShortcut();
    }
    else if(allowShortcutRemoval) {
        scheduleRemove(QLatin1String(kComputerShortcut.fileName));
    }

    if(ds.contains(QLatin1String("Network"))) {
        createNetworkShortcut();
    }
    else if(allowShortcutRemoval) {
        scheduleRemove(QLatin1String(kNetworkShortcut.fileName));
    }

    if(!toRemove.empty()) {
        Fm::FileOperation::deleteFiles(toRemove, false);
    }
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
    writeSystemShortcut(kTrashShortcut, label, iconName);
}

void DesktopWindow::createHomeShortcut() {
    const QString label = QString::fromLocal8Bit(g_get_user_name());
    writeSystemShortcut(kHomeShortcut, label, "user-home");
}

void DesktopWindow::createComputerShortcut() {
    writeSystemShortcut(kComputerShortcut, tr("Computer"), "computer");
}

void DesktopWindow::createNetworkShortcut() {
    writeSystemShortcut(kNetworkShortcut, tr("Network"), "folder-network");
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
    if(!file || !file->isShortcut()) {
        return false;
    }
    for(const SystemShortcut* shortcut : {&kTrashShortcut, &kHomeShortcut, &kComputerShortcut, &kNetworkShortcut}) {
        if(file->name() == shortcut->fileName) {
            const auto marker = QLatin1String(shortcut->marker);
            if(!matchesManagedLink(file, kShortcutMarkerKey, marker, shortcut->uri())) {
                return false;
            }
            if(outMarker) {
                *outMarker = marker;
            }
            return true;
        }
    }
    return false;
}

bool DesktopWindow::isTrashCan(const std::shared_ptr<const Fm::FileInfo>& file) const {
    QString marker;
    return isManagedShortcut(file, &marker) && marker == QLatin1String(kTrashShortcut.marker);
}

std::optional<MountedVolumeInfo> DesktopWindow::volumeForFile(
    const std::shared_ptr<const Fm::FileInfo>& file) const {
    if(!file || !file->isDesktopEntry() || !file->isShortcut() || file->isSymlink()) {
        return std::nullopt;
    }
    const QString qName = QString::fromStdString(file->name());
    if(!VolumeClassifier::isVolumeShortcutFileName(qName)) {
        return std::nullopt;
    }
    auto* app = static_cast<Application*>(qApp);
    auto volume = app ? app->volumeSource().findByFileName(qName) : std::nullopt;
    if(volume && file->target() == volume->rootUri.toStdString()) {
        return volume;
    }
    return std::nullopt;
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

void DesktopWindow::dropFiles(
    QDropEvent* event,
    Fm::FilePathList paths,
    const Fm::FilePath& destination,
    FileDropTarget target) {
    const auto action = paths.empty() || !destination.isValid() ? Qt::IgnoreAction : fileDropAction(*event, target);
    respondToDrop(event, action);
    clearDropIndicator();
    switch(action) {
    case Qt::CopyAction:
        Fm::FileOperation::copyFiles(std::move(paths), destination, this);
        break;
    case Qt::MoveAction:
        Fm::FileOperation::moveFiles(std::move(paths), destination, this);
        break;
    case Qt::LinkAction:
        Fm::FileOperation::symlinkFiles(std::move(paths), destination, this);
        break;
    default:
        break;
    }
}

void DesktopWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    // Belt-and-suspenders guard against QStyle blur helpers that listen for QEvent::Resize.
    DesktopSurface::disableBlurBehind(this);
    // Stage the updated input region without a buffer-less wl_surface.commit();
    // Qt's subsequent paint flush attaches the resized wl_buffer and commits atomically.
    refreshNoctaliaWidgets(false);
    queueRelayout(100);
}

void DesktopWindow::onFileClicked(int type, const std::shared_ptr<const Fm::FileInfo>& fileInfo) {
    if(desktopHideItems_) {
        if(type == Fm::FolderView::ActivatedClick) {
            return;
        }
        auto* menu = new QMenu(this);
        addDesktopActions(menu);
        popupContextMenu(menu);
        return;
    }

    if(fileInfo && proxyModel_ && proxyModel_->stacksEnabled()) {
        QString collapsedKey;
        if(proxyModel_->isCollapsedStackFile(fileInfo->name(), &collapsedKey)) {
            if(type == Fm::FolderView::ActivatedClick) {
                proxyModel_->setStackExpanded(collapsedKey, true);
                return;
            }
            if(type == Fm::FolderView::ContextMenuClick && selectedIndexes().size() <= 1) {
                if(const auto group = proxyModel_->groupForKey(collapsedKey); group.has_value()) {
                    showStackContextMenu(*group, false, fileInfo);
                    return;
                }
            }
        }
    }

    if(fileInfo && type == Fm::FolderView::ContextMenuClick && hasSelection()) {
        if(const auto vol = volumeForFile(fileInfo); vol.has_value() && selectedIndexes().size() == 1) {
            auto* app = static_cast<Application*>(qApp);
            const Settings& settings = app->settings();
            auto* menu = new QMenu(this);

            QAction* openAct = menu->addAction(QIcon::fromTheme(QStringLiteral("document-open")), tr("Open"));
            connect(openAct, &QAction::triggered, this, [this, fileInfo] {
                onFileClicked(Fm::FolderView::ActivatedClick, fileInfo);
            });

            if(!vol->localPath.isEmpty()) {
                QAction* termAct = menu->addAction(
                    QIcon::fromTheme(QStringLiteral("utilities-terminal")),
                    tr("Open in Terminal"));
                const QString localPath = vol->localPath;
                connect(termAct, &QAction::triggered, this, [app, localPath] {
                    app->openFolderInTerminal(Fm::FilePath::fromLocalPath(localPath.toUtf8().constData()));
                });
            }

            QAction* quickLookAct = menu->addAction(
                QIcon::fromTheme(QStringLiteral("quickview"), QIcon::fromTheme(QStringLiteral("document-preview"))),
                tr("Quick Look"));
            quickLookAct->setShortcut(QKeySequence(Qt::Key_Space));
            connect(quickLookAct, &QAction::triggered, this, &DesktopWindow::onQuickLookActivated);

            if(settings.arrangeMode() != ArrangeMode::KeepSorted && !settings.allSticky()) {
                menu->addSeparator();
                QAction* stickAct = menu->addAction(tr("Stic&k to Current Position"));
                stickAct->setCheckable(true);
                stickAct->setChecked(customItemPos_.contains(fileInfo->name()));
                connect(stickAct, &QAction::toggled, this, &DesktopWindow::onStickToCurrentPos);
            }
            addMoveToDisplaySubmenu(menu, {QString::fromStdString(fileInfo->name())});

            menu->addSeparator();
            const QString detachLabel = vol->canEject
                                            ? tr("Eject \"%1\"").arg(vol->displayName)
                                            : tr("Unmount \"%1\"").arg(vol->displayName);
            QAction* detachAct = menu->addAction(QIcon::fromTheme(QStringLiteral("media-eject")), detachLabel);
            detachAct->setEnabled(vol->canEject || vol->canUnmount);
            const QString rootUri = vol->rootUri;
            connect(detachAct, &QAction::triggered, this, [this, app, rootUri] {
                app->volumeSource().ejectOrUnmount(rootUri, this);
            });

            QAction* infoAct = menu->addAction(
                QIcon::fromTheme(QStringLiteral("document-properties")),
                tr("Get Info"));
            const MountedVolumeInfo volCopy = *vol;
            connect(infoAct, &QAction::triggered, this, [this, volCopy, fileInfo] {
                showVolumeProperties(volCopy, fileInfo);
            });

            popupContextMenu(menu);
            return;
        }

        QString marker;
        if(isManagedShortcut(fileInfo, &marker)) {
            const Settings& settings = static_cast<Application*>(qApp)->settings();
            auto* menu = new QMenu(this);
            QAction* openAct = menu->addAction(QIcon::fromTheme(QStringLiteral("document-open")), tr("Open"));
            connect(openAct, &QAction::triggered, this, [this, fileInfo] {
                onFileClicked(Fm::FolderView::ActivatedClick, fileInfo);
            });

            if(settings.arrangeMode() != ArrangeMode::KeepSorted && !settings.allSticky()) {
                QAction* stickAct = menu->addAction(tr("Stic&k to Current Position"));
                stickAct->setCheckable(true);
                stickAct->setChecked(customItemPos_.contains(fileInfo->name()));
                connect(stickAct, &QAction::toggled, this, &DesktopWindow::onStickToCurrentPos);
            }
            addMoveToDisplaySubmenu(menu, {QString::fromStdString(fileInfo->name())});

            if(marker == QLatin1String(kTrashShortcut.marker)) {
                menu->addSeparator();
                QAction* emptyAct = menu->addAction(QIcon::fromTheme(QStringLiteral("trash-empty")), tr("Empty Trash"));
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

            popupContextMenu(menu);
            return;
        }
    }

    DesktopView::onFileClicked(type, fileInfo);
}

void DesktopWindow::prepareFileMenu(Fm::FileMenu* menu) {
    DesktopView::prepareFileMenu(menu);

    if(QAction* createAct = menu->createAction()) {
        if(QMenu* createSub = createAct->menu()) {
            for(QAction* act : createSub->actions()) {
                if(!act || act->isSeparator()) {
                    break;
                }
                act->setProperty(kBuiltinCreateActionProp, true);
            }
            installCreateMenuTemplateFormatter(createSub);
        }
    }

    auto* app = static_cast<Application*>(qApp);
    const auto files = menu->files();
    const auto movable = collectMovableSelection(files);
    if(!movable.empty()) {
        const int count = static_cast<int>(movable.size());
        const QString label = (count == 1)
                                  ? tr("New Folder with Selection (1 Item)")
                                  : tr("New Folder with Selection (%n Items)", nullptr, count);
        auto* newFolderSelAct = new QAction(
            QIcon::fromTheme(QStringLiteral("folder-new")),
            label,
            menu);
        if(app) {
            newFolderSelAct->setShortcut(app->shortcuts().value(QStringLiteral("actionNewFolderWithSelection")));
        }
        connect(newFolderSelAct, &QAction::triggered, this, &DesktopWindow::onNewFolderWithSelectionActivated);
        QAction* firstAct = menu->actions().isEmpty() ? nullptr : menu->actions().constFirst();
        menu->insertAction(firstAct, newFolderSelAct);
        menu->insertSeparator(firstAct);
    }

    if(files.size() == 1 && proxyModel_ && proxyModel_->stacksEnabled() && files.front()) {
        const QString stackKey = proxyModel_->stackKeyForFile(files.front()->name());
        if(!stackKey.isEmpty() && proxyModel_->isStackExpanded(stackKey)) {
            if(const auto group = proxyModel_->groupForKey(stackKey); group.has_value()) {
                auto* collapseAct = new QAction(
                    QIcon::fromTheme(QStringLiteral("go-up"), QIcon::fromTheme(QStringLiteral("view-group"))),
                    tr("Collapse \"%1\" Stack").arg(group->title),
                    menu);
                connect(collapseAct, &QAction::triggered, this, [this, stackKey] {
                    if(proxyModel_) {
                        proxyModel_->setStackExpanded(stackKey, false);
                    }
                });
                QAction* firstAct = menu->actions().isEmpty() ? nullptr : menu->actions().constFirst();
                menu->insertAction(firstAct, collapseAct);
                menu->insertSeparator(firstAct);
            }
        }
    }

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

    QAction* sep2 = menu->separator2();
    bool insertedExtraSection = false;
    auto ensureExtraSeparator = [&] {
        if(!insertedExtraSection) {
            menu->insertSeparator(sep2);
            insertedExtraSection = true;
        }
    };

    const Settings& settings = app->settings();
    if(!settings.useStacks() && settings.arrangeMode() != ArrangeMode::KeepSorted && !settings.allSticky()) {
        auto* stickAct = new QAction(tr("Stic&k to Current Position"), menu);
        stickAct->setCheckable(true);
        ensureExtraSeparator();
        menu->insertAction(sep2, stickAct);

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

    QStringList movableDisplayNames;
    movableDisplayNames.reserve(static_cast<qsizetype>(files.size()));
    for(const auto& file : files) {
        if(file && !(proxyModel_ && proxyModel_->isCollapsedStackFile(file->name()))) {
            movableDisplayNames.append(QString::fromStdString(file->name()));
        }
    }
    if(settings.multiScreenPolicy() == MultiScreenPolicy::Independent
       && !movableDisplayNames.isEmpty()
       && app->connectedScreenNames().size() >= 2) {
        ensureExtraSeparator();
        addMoveToDisplaySubmenu(menu, movableDisplayNames, sep2);
    }

    if(!movable.empty()) {
        ensureExtraSeparator();
        addColorTagsSubmenu(menu, movable, sep2);
    }
}

void DesktopWindow::addMoveToDisplaySubmenu(
    QMenu* menu,
    const QStringList& fileNames,
    QAction* beforeAction) {
    auto* app = static_cast<Application*>(qApp);
    if(!menu || !app || fileNames.isEmpty()) {
        return;
    }
    if(app->settings().multiScreenPolicy() != MultiScreenPolicy::Independent) {
        return;
    }
    const QStringList connected = app->connectedScreenNames();
    if(connected.size() < 2) {
        return;
    }
    QStringList targets;
    for(const QString& scr : connected) {
        if(!scr.isEmpty() && scr != screenName_) {
            targets.append(scr);
        }
    }
    if(targets.isEmpty()) {
        return;
    }

    auto* moveMenu = new QMenu(tr("Move to Display"), menu);
    moveMenu->setIcon(QIcon::fromTheme(QStringLiteral("video-display")));
    for(const QString& targetScreen : std::as_const(targets)) {
        QAction* act = moveMenu->addAction(targetScreen);
        connect(act, &QAction::triggered, this, [this, app, fileNames, targetScreen] {
            removeCustomPositionsForFiles(fileNames);
            app->moveItemsToScreen(fileNames, targetScreen);
        });
    }
    if(beforeAction) {
        menu->insertMenu(beforeAction, moveMenu);
    }
    else {
        menu->addMenu(moveMenu);
    }
}

void DesktopWindow::addColorTagsSubmenu(
    QMenu* menu,
    const Fm::FileInfoList& files,
    QAction* beforeAction) {
    auto* app = static_cast<Application*>(qApp);
    if(!menu || !app || files.empty()) {
        return;
    }

    struct TagTarget {
        QString fileName;
        QString localPath;
        QStringList currentTags;
    };
    QVector<TagTarget> targets;
    targets.reserve(static_cast<qsizetype>(files.size()));
    for(const auto& info : files) {
        if(!info || !info->isNative()) {
            continue;
        }
        const auto local = info->path().localPath();
        if(!local) {
            continue;
        }
        const QString pathStr = QString::fromUtf8(local.get());
        targets.push_back(TagTarget{
            QString::fromStdString(info->name()),
            pathStr,
            FileTagUtils::readNativeTags(pathStr)
        });
    }
    if(targets.isEmpty()) {
        return;
    }

    auto* tagsMenu = new QMenu(tr("Tags"), menu);
    tagsMenu->setIcon(QIcon::fromTheme(QStringLiteral("tag"), QIcon::fromTheme(QStringLiteral("color-picker"))));

    const auto& presets = FileTagUtils::presetColorTags();
    for(const ColorTagDef& preset : presets) {
        bool allHave = true;
        for(const TagTarget& t : std::as_const(targets)) {
            if(!FileTagUtils::containsTag(t.currentTags, preset.id)) {
                allHave = false;
                break;
            }
        }
        QAction* act = tagsMenu->addAction(makeColorDotIcon(preset.color), preset.displayName);
        act->setCheckable(true);
        act->setChecked(allHave);
        const QString tagId = preset.id;
        const bool nextPresent = !allHave;
        connect(act, &QAction::triggered, this, [this, app, targets, tagId, nextPresent] {
            QStringList changedNames;
            QString firstError;
            for(const TagTarget& t : targets) {
                const QStringList latest = FileTagUtils::readNativeTags(t.localPath);
                const QStringList updated = FileTagUtils::setTagPresent(latest, tagId, nextPresent);
                QString err;
                if(FileTagUtils::writeNativeTags(t.localPath, updated, &err)) {
                    changedNames.append(t.fileName);
                }
                else if(firstError.isEmpty()) {
                    firstError = err;
                }
            }
            if(!changedNames.isEmpty()) {
                app->notifyFileTagsChanged(changedNames);
            }
            if(!firstError.isEmpty()) {
                QMessageBox::warning(
                    this,
                    tr("Unable to Update Tags"),
                    tr("Failed to write extended file attributes (user.xdg.tags):\n%1").arg(firstError));
            }
        });
    }

    tagsMenu->addSeparator();
    QAction* editCustomAct = tagsMenu->addAction(
        QIcon::fromTheme(QStringLiteral("document-edit")),
        tr("Edit Custom Tags..."));
    connect(editCustomAct, &QAction::triggered, this, [this, app, targets] {
        const bool editShared = targets.size() > 1;
        QStringList originalTags = targets.constFirst().currentTags;
        for(auto target = targets.cbegin() + 1; target != targets.cend(); ++target) {
            const QStringList& fileTags = target->currentTags;
            originalTags.removeIf([&fileTags](const QString& tag) {
                return !FileTagUtils::containsTag(fileTags, tag);
            });
        }
        bool ok = false;
        const QString entered = QInputDialog::getText(
            this,
            editShared ? tr("Edit Shared Tags") : tr("Edit Tags"),
            tr("Comma-separated tags (stored in user.xdg.tags):"),
            QLineEdit::Normal,
            FileTagUtils::joinTags(originalTags),
            &ok);
        if(!ok) {
            return;
        }
        const QStringList editedTags = FileTagUtils::parseTags(entered);
        if(editedTags == originalTags) {
            return;
        }

        QStringList changedNames;
        QString firstError;
        for(const TagTarget& t : targets) {
            QString err;
            QStringList updatedTags = editedTags;
            if(editShared) {
                const QStringList latestTags = FileTagUtils::readNativeTags(t.localPath, &err);
                if(err.isEmpty()) {
                    updatedTags = FileTagUtils::applySharedTagEdit(latestTags, originalTags, editedTags);
                    if(updatedTags == latestTags) {
                        continue;
                    }
                }
            }
            if(err.isEmpty() && FileTagUtils::writeNativeTags(t.localPath, updatedTags, &err)) {
                changedNames.append(t.fileName);
            }
            else if(firstError.isEmpty()) {
                firstError = err;
            }
        }
        if(!changedNames.isEmpty()) {
            app->notifyFileTagsChanged(changedNames);
        }
        if(!firstError.isEmpty()) {
            QMessageBox::warning(
                this,
                tr("Unable to Update Tags"),
                tr("Failed to update extended file attributes (user.xdg.tags):\n%1").arg(firstError));
        }
    });

    bool anyHasColorTag = false;
    for(const TagTarget& t : std::as_const(targets)) {
        if(!FileTagUtils::extractColorTags(t.currentTags, 1).isEmpty()) {
            anyHasColorTag = true;
            break;
        }
    }
    QAction* clearColorsAct = tagsMenu->addAction(
        QIcon::fromTheme(QStringLiteral("edit-clear")),
        tr("Clear Color Tags"));
    clearColorsAct->setEnabled(anyHasColorTag);
    connect(clearColorsAct, &QAction::triggered, this, [this, app, targets] {
        QStringList changedNames;
        QString firstError;
        for(const TagTarget& t : targets) {
            const QStringList latest = FileTagUtils::readNativeTags(t.localPath);
            const QStringList updated = FileTagUtils::clearColorTags(latest);
            QString err;
            if(FileTagUtils::writeNativeTags(t.localPath, updated, &err)) {
                changedNames.append(t.fileName);
            }
            else if(firstError.isEmpty()) {
                firstError = err;
            }
        }
        if(!changedNames.isEmpty()) {
            app->notifyFileTagsChanged(changedNames);
        }
        if(!firstError.isEmpty()) {
            QMessageBox::warning(
                this,
                tr("Unable to Update Tags"),
                tr("Failed to write extended file attributes (user.xdg.tags):\n%1").arg(firstError));
        }
    });

    if(beforeAction) {
        menu->insertMenu(beforeAction, tagsMenu);
    }
    else {
        menu->addMenu(tagsMenu);
    }
}

Fm::FileInfoList DesktopWindow::collectMovableSelection(const Fm::FileInfoList& source) const {
    Fm::FileInfoList movable;
    movable.reserve(source.size());
    for(const auto& info : source) {
        if(!info || !info->isNative()) {
            continue;
        }
        if(isManagedShortcut(info) || volumeForFile(info).has_value()) {
            continue;
        }
        if(proxyModel_ && proxyModel_->isCollapsedStackFile(info->name())) {
            continue;
        }
        movable.push_back(info);
    }
    return movable;
}

void DesktopWindow::tryStartPendingNewFolderRename() {
    if(pendingNewFolderRename_.isEmpty() || !proxyModel_ || !listView_ || desktopHideItems_) {
        return;
    }
    if(pendingNewFolderTimer_.isValid() && pendingNewFolderTimer_.elapsed() > 5000) {
        pendingNewFolderRename_.clear();
        return;
    }
    const std::string targetName = pendingNewFolderRename_.toStdString();
    const int rows = proxyModel_->rowCount();
    for(int r = 0; r < rows; ++r) {
        const QModelIndex idx = proxyModel_->index(r, 0);
        const auto info = proxyModel_->fileInfoFromIndex(idx);
        if(info && info->name() == targetName) {
            pendingNewFolderRename_.clear();
            const QPersistentModelIndex persistent(idx);
            QTimer::singleShot(0, this, [this, persistent] {
                if(!persistent.isValid() || !listView_ || desktopHideItems_) {
                    return;
                }
                if(QItemSelectionModel* sel = selectionModel()) {
                    sel->setCurrentIndex(persistent, QItemSelectionModel::ClearAndSelect);
                }
                else {
                    listView_->setCurrentIndex(persistent);
                }
                listView_->setFocus(Qt::OtherFocusReason);
                listView_->edit(persistent);
            });
            return;
        }
    }
}

void DesktopWindow::onNewFolderWithSelectionActivated() {
    if(desktopHideItems_ || !proxyModel_ || !listView_) {
        return;
    }
    const auto movable = collectMovableSelection(selectedFiles());
    if(movable.empty()) {
        return;
    }
    const QString desktopDir = XdgDir::readDesktopDir();
    QDir dir(desktopDir);
    if(!dir.exists()) {
        return;
    }

    const QStringList existing = dir.entryList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    const QString folderName = ScreenAssignmentResolver::uniqueFolderName(
        tr("New Folder With Items"), existing);

    auto* app = static_cast<Application*>(qApp);
    const Settings& settings = app->settings();
    const LayoutConfig cfg = buildLayoutConfig(getDesktopScreen());

    // Preserve the primary selected item's visual slot for the newly created folder.
    bool hasAnchorPos = false;
    QPoint anchorPos;
    std::unordered_set<std::string> movableNames;
    movableNames.reserve(movable.size());
    for(const auto& info : movable) {
        movableNames.insert(info->name());
    }

    QModelIndex anchorIdx = listView_->currentIndex();
    if(anchorIdx.isValid()) {
        const auto curInfo = proxyModel_->fileInfoFromIndex(anchorIdx);
        if(!curInfo || !movableNames.contains(curInfo->name())) {
            anchorIdx = QModelIndex();
        }
    }
    if(!anchorIdx.isValid()) {
        const int rows = proxyModel_->rowCount();
        for(int r = 0; r < rows; ++r) {
            const QModelIndex idx = proxyModel_->index(r, 0);
            const auto info = proxyModel_->fileInfoFromIndex(idx);
            if(info && movableNames.contains(info->name())) {
                anchorIdx = idx;
                break;
            }
        }
    }
    if(anchorIdx.isValid()) {
        const auto anchorInfo = proxyModel_->fileInfoFromIndex(anchorIdx);
        if(anchorInfo) {
            const auto posIt = customItemPos_.find(anchorInfo->name());
            if(posIt != customItemPos_.cend()) {
                anchorPos = posIt->second;
                hasAnchorPos = true;
            }
            else {
                const QRect vr = listView_->visualRect(anchorIdx);
                if(!vr.isEmpty()) {
                    const int xOffset = (cfg.cellSize.width() - vr.width()) / 2;
                    anchorPos = vr.topLeft() - QPoint(xOffset, 0);
                    hasAnchorPos = true;
                }
            }
        }
    }

    if(!dir.mkdir(folderName)) {
        QMessageBox::warning(
            this,
            tr("Error"),
            tr("Could not create folder \"%1\" in %2.").arg(folderName, desktopDir));
        return;
    }

    if(settings.multiScreenPolicy() == MultiScreenPolicy::Independent && !screenName_.isEmpty()) {
        app->screenAssignments().assignFile(folderName, screenName_);
    }

    if(!settings.useStacks() && cfg.arrangeMode != ArrangeMode::KeepSorted && !cfg.workArea.isEmpty()) {
        for(const std::string& movedName : movableNames) {
            customItemPos_.erase(movedName);
            itemZOrder_.erase(movedName);
        }
        if(hasAnchorPos) {
            const std::string folderKey = folderName.toStdString();
            customItemPos_[folderKey] = (cfg.arrangeMode == ArrangeMode::Free)
                                            ? IconLayoutEngine::clampFreePosition(cfg, anchorPos)
                                            : IconLayoutEngine::alignToGrid(cfg, anchorPos);
            if(cfg.arrangeMode == ArrangeMode::Free) {
                IconLayoutEngine::raiseInZOrder(itemZOrder_, {folderKey});
                invalidateFreeVisualOrder();
            }
        }
        storeCustomPos();
    }

    pendingNewFolderRename_ = folderName;
    pendingNewFolderTimer_.restart();

    Fm::FilePathList srcPaths;
    srcPaths.reserve(movable.size());
    for(const auto& info : movable) {
        srcPaths.push_back(info->path());
    }
    const QString destFullPath = desktopDir + QLatin1Char('/') + folderName;
    const Fm::FilePath destPath = Fm::FilePath::fromLocalPath(destFullPath.toUtf8().constData());
    Fm::FileOperation::moveFiles(srcPaths, destPath, this);
}

void DesktopWindow::cancelSpringLoad() {
    if(springLoadTimer_) {
        springLoadTimer_->stop();
    }
    if(springPulseTimer_) {
        springPulseTimer_->stop();
    }
    const bool hadVisual = springPulseOn_ || springLoadTargetIndex_.isValid();
    QRect dirtyRect = dropRect_;
    if(dirtyRect.isNull() && springLoadTargetIndex_.isValid() && listView_) {
        dirtyRect = listView_->visualRect(springLoadTargetIndex_);
    }
    springLoadTargetIndex_ = QPersistentModelIndex();
    springLoadedThisHover_ = false;
    springPulseOn_ = false;
    if(hadVisual && !dirtyRect.isNull()) {
        updateViewportForRect(dirtyRect);
    }
}

void DesktopWindow::updateSpringLoadTarget(const QModelIndex& dropIndex, bool isTrash, bool dragOnSelf) {
    const auto* app = static_cast<Application*>(qApp);
    if(!app || !app->settings().springLoadedFolders() || !dropIndex.isValid() || isTrash || dragOnSelf
       || !proxyModel_ || desktopHideItems_) {
        cancelSpringLoad();
        return;
    }

    const auto info = proxyModel_->fileInfoFromIndex(dropIndex);
    const bool isSpringTarget = info
                                && (info->isDir() || volumeForFile(info).has_value())
                                && !proxyModel_->isCollapsedStackFile(info->name());
    if(!isSpringTarget) {
        cancelSpringLoad();
        return;
    }

    if(springLoadTargetIndex_.isValid() && springLoadTargetIndex_ == dropIndex) {
        return;
    }

    cancelSpringLoad();
    springLoadTargetIndex_ = QPersistentModelIndex(dropIndex);
    springLoadedThisHover_ = false;
    springPulseOn_ = false;

    const int delayMs = app->settings().springLoadedDelayMs();
    if(springLoadTimer_) {
        springLoadTimer_->start(delayMs);
    }
    if(springPulseTimer_) {
        const int leadInMs = std::max(0, delayMs - 330);
        springPulseTimer_->start(leadInMs);
    }
}

void DesktopWindow::onSpringPulseTimeout() {
    if(!springLoadTimer_ || !springLoadTimer_->isActive() || !springLoadTargetIndex_.isValid()) {
        springPulseOn_ = false;
        return;
    }
    springPulseOn_ = !springPulseOn_;
    if(!dropRect_.isNull()) {
        updateViewportForRect(dropRect_);
    }
    else if(listView_) {
        updateViewportForRect(listView_->visualRect(springLoadTargetIndex_));
    }
    if(springPulseTimer_) {
        springPulseTimer_->start(110);
    }
}

void DesktopWindow::onSpringLoadTimeout() {
    if(springPulseTimer_) {
        springPulseTimer_->stop();
    }
    springPulseOn_ = false;
    if(!springLoadTargetIndex_.isValid() || !proxyModel_ || desktopHideItems_) {
        cancelSpringLoad();
        return;
    }
    const auto info = proxyModel_->fileInfoFromIndex(springLoadTargetIndex_);
    springLoadedThisHover_ = true;
    if(!dropRect_.isNull()) {
        updateViewportForRect(dropRect_);
    }
    if(!info) {
        return;
    }
    QString targetUri;
    if(const auto vol = volumeForFile(info); vol.has_value()) {
        targetUri = vol->rootUri;
    }
    else if(info->isDir()) {
        if(auto uri = info->path().uri()) {
            targetUri = QString::fromUtf8(uri.get());
        }
    }
    if(targetUri.isEmpty()) {
        return;
    }
    const auto* app = static_cast<Application*>(qApp);
    FolderLaunchOptions opts;
    opts.fileManagerOverride = fileLauncher_.fileManagerOverride();
    opts.preferNewWindow = !app || app->settings().springLoadedNewWindow();
    opts.sourceWindow = windowHandle();
    opts.inputSerial = dragStartInputSerial_;
    ExternalLauncher::openUrisExternally({targetUri}, opts);
}

void DesktopWindow::prepareFolderMenu(Fm::FolderMenu* menu) {
    DesktopView::prepareFolderMenu(menu);

    // Collapse libfm-qt's single-item separator islands into a compact primary edit/create group.
    menu->removeAction(menu->separator1());
    menu->removeAction(menu->separator2());
    menu->removeAction(menu->separator3());
    menu->removeAction(menu->separator4());
    menu->removeAction(menu->propertiesAction());

    // Place "Create Launcher..." with the built-in creation items (before any template separator)
    // so first-open async template loading and cached opens share the exact same order, and
    // strip libfm-qt's verbose "<ext> (<MIME description>)" template suffixes.
    if(QAction* createAct = menu->createAction()) {
        if(createAct->icon().isNull()) {
            createAct->setIcon(QIcon::fromTheme(QStringLiteral("document-new")));
        }
        if(QMenu* createSub = createAct->menu()) {
            QAction* templateSep = nullptr;
            const QList<QAction*> existing = createSub->actions();
            for(QAction* act : existing) {
                if(!act) {
                    continue;
                }
                if(act->isSeparator()) {
                    templateSep = act;
                    break;
                }
                act->setProperty(kBuiltinCreateActionProp, true);
            }
            auto* launcherAct = new QAction(
                QIcon::fromTheme(QStringLiteral("application-x-executable")),
                tr("Create Launcher..."),
                createSub);
            launcherAct->setProperty(kBuiltinCreateActionProp, true);
            connect(launcherAct, &QAction::triggered, this, &DesktopWindow::onCreatingShortcut);
            if(templateSep) {
                createSub->insertAction(templateSep, launcherAct);
            }
            else {
                createSub->addAction(launcherAct);
            }
            installCreateMenuTemplateFormatter(createSub);
        }
    }

    // Move Sort and Show Hidden into our View submenu so the top-level menu stays short and aligned.
    QAction* sortAct = menu->sortAction();
    if(sortAct) {
        menu->removeAction(sortAct);
    }
    QAction* showHiddenAct = menu->showHiddenAction();
    if(showHiddenAct) {
        menu->removeAction(showHiddenAct);
        connect(showHiddenAct, &QAction::triggered, this, [](bool checked) {
            static_cast<Application*>(qApp)->settings().setDesktopShowHidden(checked);
        });
    }

    // Strip any leading/trailing or duplicate separators left behind by custom actions.
    QAction* prevVisible = nullptr;
    const QList<QAction*> currentActs = menu->actions();
    for(QAction* act : currentActs) {
        if(!act || !act->isVisible()) {
            continue;
        }
        if(act->isSeparator() && (!prevVisible || prevVisible->isSeparator())) {
            menu->removeAction(act);
            continue;
        }
        prevVisible = act;
    }
    if(prevVisible && prevVisible->isSeparator()) {
        menu->removeAction(prevVisible);
    }

    addDesktopActions(menu, sortAct, showHiddenAct);
}

void DesktopWindow::addStackGroupBySubmenu(QMenu* parentMenu) {
    const Settings& settings = static_cast<Application*>(qApp)->settings();
    QMenu* groupMenu = parentMenu->addMenu(tr("Group Stacks By"));
    auto* groupActions = new QActionGroup(groupMenu);
    groupActions->setExclusive(true);

    auto addGroup = [&](const QString& label, StackGroupBy mode) {
        QAction* act = groupMenu->addAction(label);
        act->setCheckable(true);
        act->setChecked(settings.stackGroupBy() == mode);
        groupActions->addAction(act);
        connect(act, &QAction::triggered, this, [mode] {
            auto* app = static_cast<Application*>(qApp);
            app->settings().setStackGroupBy(mode);
            app->settings().setUseStacks(true);
            app->settings().save();
            app->updateDesktopsFromSettings(false);
        });
    };

    addGroup(tr("Kind"), StackGroupBy::Kind);
    addGroup(tr("Date Modified"), StackGroupBy::DateModified);
    addGroup(tr("Date Created"), StackGroupBy::DateCreated);
    addGroup(tr("Tags"), StackGroupBy::Tags);
}

void DesktopWindow::showStackContextMenu(
    const StackGroup& group,
    bool isExpanded,
    const std::shared_ptr<const Fm::FileInfo>& topFile) {
    if(!proxyModel_) {
        return;
    }
    auto* menu = new QMenu(this);
    const QString key = group.key;

    if(isExpanded) {
        QAction* collapseAct = menu->addAction(
            QIcon::fromTheme(QStringLiteral("go-up")),
            tr("Collapse \"%1\" Stack").arg(group.title));
        connect(collapseAct, &QAction::triggered, this, [this, key] {
            if(proxyModel_) {
                proxyModel_->setStackExpanded(key, false);
            }
        });
    }
    else {
        QAction* expandAct = menu->addAction(
            QIcon::fromTheme(QStringLiteral("view-group"), QIcon::fromTheme(QStringLiteral("document-open"))),
            tr("Expand \"%1\" (%n items)", nullptr, static_cast<int>(group.members.size())).arg(group.title));
        connect(expandAct, &QAction::triggered, this, [this, key] {
            if(proxyModel_) {
                proxyModel_->setStackExpanded(key, true);
            }
        });
        if(topFile) {
            QAction* previewAct = menu->addAction(
                QIcon::fromTheme(QStringLiteral("quickview"), QIcon::fromTheme(QStringLiteral("document-preview"))),
                tr("Quick Look Top Item"));
            connect(previewAct, &QAction::triggered, this, &DesktopWindow::onQuickLookActivated);
        }
    }

    menu->addSeparator();
    addStackGroupBySubmenu(menu);
    if(proxyModel_->hasCollapsedStacks()) {
        QAction* expandAllAct = menu->addAction(tr("Expand All Stacks"));
        connect(expandAllAct, &QAction::triggered, this, [this] {
            if(proxyModel_) {
                proxyModel_->expandAllStacks();
            }
        });
    }
    if(proxyModel_->hasExpandedStacks()) {
        QAction* collapseAllAct = menu->addAction(tr("Collapse All Stacks"));
        connect(collapseAllAct, &QAction::triggered, this, [this] {
            if(proxyModel_) {
                proxyModel_->collapseAllStacks();
            }
        });
    }

    menu->addSeparator();
    QAction* useStacksAct = menu->addAction(tr("Use Stacks"));
    useStacksAct->setCheckable(true);
    useStacksAct->setChecked(static_cast<Application*>(qApp)->settings().useStacks());
    connect(useStacksAct, &QAction::triggered, this, [](bool checked) {
        static_cast<Application*>(qApp)->setStacksEnabled(checked);
    });

    popupContextMenu(menu);
}

void DesktopWindow::addDesktopActions(
    QMenu* menu,
    QAction* sortAction,
    QAction* showHiddenAction) {
    auto* app = static_cast<Application*>(qApp);
    Settings& settings = app->settings();

    if(!desktopHideItems_) {
        if(!menu->actions().isEmpty()) {
            menu->addSeparator();
        }

        if(!settings.useStacks() && settings.arrangeMode() != ArrangeMode::KeepSorted) {
            QMenu* cleanUpMenu = menu->addMenu(
                QIcon::fromTheme(QStringLiteral("view-grid")),
                tr("Clean Up"));
            QAction* cleanUpNowAct = cleanUpMenu->addAction(
                QIcon::fromTheme(QStringLiteral("view-grid")),
                tr("Clean Up Now"));
            cleanUpNowAct->setShortcut(app->shortcuts().value(QStringLiteral("actionCleanUp")));
            connect(cleanUpNowAct, &QAction::triggered, this, &DesktopWindow::cleanUpIcons);

            cleanUpMenu->addSeparator();
            auto addCleanUpBy = [&](const QString& label, CleanUpCriterion criterion) {
                QAction* act = cleanUpMenu->addAction(label);
                connect(act, &QAction::triggered, this, [this, criterion] {
                    cleanUpIconsBy(criterion);
                });
            };
            addCleanUpBy(tr("By Name"), CleanUpCriterion::Name);
            addCleanUpBy(tr("By Kind"), CleanUpCriterion::Kind);
            addCleanUpBy(tr("By Date Modified"), CleanUpCriterion::DateModified);
            addCleanUpBy(tr("By Date Created"), CleanUpCriterion::DateCreated);
            addCleanUpBy(tr("By Size"), CleanUpCriterion::Size);
        }

        QMenu* stacksMenu = menu->addMenu(
            QIcon::fromTheme(QStringLiteral("object-group"), QIcon::fromTheme(QStringLiteral("view-group"))),
            tr("Stacks"));
        QAction* stacksAct = stacksMenu->addAction(tr("Use Stacks"));
        stacksAct->setCheckable(true);
        stacksAct->setChecked(settings.useStacks());
        connect(stacksAct, &QAction::triggered, this, [](bool checked) {
            static_cast<Application*>(qApp)->setStacksEnabled(checked);
        });

        stacksMenu->addSeparator();
        auto* groupActions = new QActionGroup(stacksMenu);
        groupActions->setExclusive(true);
        auto addStackGroup = [&](const QString& label, StackGroupBy mode) {
            QAction* act = stacksMenu->addAction(label);
            act->setCheckable(true);
            act->setChecked(settings.stackGroupBy() == mode);
            groupActions->addAction(act);
            connect(act, &QAction::triggered, this, [mode] {
                auto* a = static_cast<Application*>(qApp);
                a->settings().setStackGroupBy(mode);
                a->settings().setUseStacks(true);
                a->settings().save();
                a->updateDesktopsFromSettings(false);
            });
        };
        addStackGroup(tr("Group by Kind"), StackGroupBy::Kind);
        addStackGroup(tr("Group by Date Modified"), StackGroupBy::DateModified);
        addStackGroup(tr("Group by Date Created"), StackGroupBy::DateCreated);
        addStackGroup(tr("Group by Tags"), StackGroupBy::Tags);

        if(settings.useStacks() && proxyModel_ && proxyModel_->hasAnyStacks()) {
            const bool canExpand = proxyModel_->hasCollapsedStacks();
            const bool canCollapse = proxyModel_->hasExpandedStacks();
            if(canExpand || canCollapse) {
                stacksMenu->addSeparator();
            }
            if(canExpand) {
                QAction* expandAllAct = stacksMenu->addAction(tr("Expand All Stacks"));
                connect(expandAllAct, &QAction::triggered, this, [this] {
                    if(proxyModel_) {
                        proxyModel_->expandAllStacks();
                    }
                });
            }
            if(canCollapse) {
                QAction* collapseAllAct = stacksMenu->addAction(tr("Collapse All Stacks"));
                connect(collapseAllAct, &QAction::triggered, this, [this] {
                    if(proxyModel_) {
                        proxyModel_->collapseAllStacks();
                    }
                });
            }
        }

        QMenu* viewMenu = menu->addMenu(
            QIcon::fromTheme(QStringLiteral("view-choose"), QIcon::fromTheme(QStringLiteral("view-sort"))),
            tr("View"));
        if(sortAction) {
            viewMenu->addAction(sortAction);
            viewMenu->addSeparator();
        }
        auto* arrangeGroup = new QActionGroup(viewMenu);
        arrangeGroup->setExclusive(true);
        auto addMode = [&](const QString& label, ArrangeMode mode) {
            QAction* act = viewMenu->addAction(label);
            act->setCheckable(true);
            act->setChecked(settings.arrangeMode() == mode);
            act->setEnabled(!settings.useStacks());
            arrangeGroup->addAction(act);
            connect(act, &QAction::triggered, this, [mode] {
                auto* a = static_cast<Application*>(qApp);
                a->settings().setArrangeMode(mode);
                a->settings().save();
                a->updateDesktopsFromSettings(false);
            });
        };
        addMode(tr("Snap to Grid"), ArrangeMode::SnapToGrid);
        addMode(tr("Keep Sorted"), ArrangeMode::KeepSorted);
        addMode(tr("Free Placement"), ArrangeMode::Free);

        viewMenu->addSeparator();
        if(showHiddenAction) {
            viewMenu->addAction(showHiddenAction);
        }
        QAction* hideAct = viewMenu->addAction(tr("Hide Desktop Items"));
        hideAct->setCheckable(true);
        hideAct->setChecked(false);
        connect(hideAct, &QAction::triggered, this, &DesktopWindow::toggleItemsHidden);

        if(folderInfo() && folderInfo()->isNative()) {
            menu->addSeparator();
            addOpenFolderActions(menu);
        }
    }
    else {
        // Keep a one-click toggle at the top level while desktop icons are hidden.
        QAction* hideAct = menu->addAction(tr("Hide Desktop Items"));
        hideAct->setCheckable(true);
        hideAct->setChecked(true);
        connect(hideAct, &QAction::triggered, this, &DesktopWindow::toggleItemsHidden);
    }

    menu->addSeparator();
    if(settings.showNoctaliaMenuActions() && NoctaliaBridge::isAvailable()) {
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
        cancelSpringLoad();
        listView_->clearFocus();
        setCursor(Qt::ArrowCursor);
    }
    update();
}

void DesktopWindow::toggleItemsHidden() {
    setItemsHidden(!desktopHideItems_);
}

void DesktopWindow::cleanUpIcons() {
    if(proxyModel_ && proxyModel_->stacksEnabled()) {
        queueRelayout();
        return;
    }
    customItemPos_.clear();
    customPosStorage_.clear();
    itemZOrder_.clear();
    invalidateFreeVisualOrder();
    positionsDirty_ = true;
    saveItemPositions();
    queueRelayout();
}

void DesktopWindow::cleanUpIconsBy(CleanUpCriterion criterion) {
    if(!proxyModel_) {
        return;
    }
    auto* app = static_cast<Application*>(qApp);
    Settings& settings = app->settings();
    if(settings.useStacks()) {
        return;
    }

    if(settings.arrangeMode() == ArrangeMode::KeepSorted) {
        switch(criterion) {
        case CleanUpCriterion::Kind:
            settings.setDesktopSortColumn(Fm::FolderModel::ColumnFileType);
            settings.setDesktopSortOrder(Qt::AscendingOrder);
            break;
        case CleanUpCriterion::DateModified:
            settings.setDesktopSortColumn(Fm::FolderModel::ColumnFileMTime);
            settings.setDesktopSortOrder(Qt::DescendingOrder);
            break;
        case CleanUpCriterion::DateCreated:
            settings.setDesktopSortColumn(Fm::FolderModel::ColumnFileCrTime);
            settings.setDesktopSortOrder(Qt::DescendingOrder);
            break;
        case CleanUpCriterion::Size:
            settings.setDesktopSortColumn(Fm::FolderModel::ColumnFileSize);
            settings.setDesktopSortOrder(Qt::DescendingOrder);
            break;
        case CleanUpCriterion::Name:
        default:
            settings.setDesktopSortColumn(Fm::FolderModel::ColumnFileName);
            settings.setDesktopSortOrder(Qt::AscendingOrder);
            break;
        }
        proxyModel_->sort(settings.desktopSortColumn(), settings.desktopSortOrder());
        settings.save();
        queueRelayout();
        return;
    }

    const LayoutConfig cfg = buildLayoutConfig(getDesktopScreen());
    if(cfg.workArea.isEmpty()) {
        return;
    }

    struct CleanUpEntry {
        LayoutItem layout;
        QString displayName;
        QString mimeDesc;
        int kindRank = 0;
        std::uint64_t mtime = 0;
        std::uint64_t crtime = 0;
        std::uint64_t size = 0;
        bool isVolume = false;
        bool isDir = false;
        bool isHidden = false;
    };

    const int rowCount = proxyModel_->rowCount();
    std::vector<CleanUpEntry> entries;
    entries.reserve(static_cast<size_t>(rowCount));

    for(int row = 0; row < rowCount; ++row) {
        const QModelIndex idx = proxyModel_->index(row, 0);
        const auto info = proxyModel_->fileInfoFromIndex(idx);
        if(!info) {
            continue;
        }
        CleanUpEntry e;
        e.layout.name = info->name();
        const QVariant sizeHint = idx.data(Qt::SizeHintRole);
        e.layout.visualWidth = sizeHint.isValid() ? sizeHint.toSize().width() : cfg.cellSize.width();
        e.displayName = info->displayName();
        e.mtime = info->mtime();
        e.crtime = (info->crtime() > 0) ? info->crtime() : info->mtime();
        e.size = info->size();
        e.isVolume = volumeForFile(info).has_value();
        e.isDir = info->isDir();
        e.isHidden = info->isHidden();

        if(criterion == CleanUpCriterion::Kind) {
            StackItemInput in;
            in.fileName = info->name();
            in.displayName = e.displayName;
            in.isDir = e.isDir;
            in.isDesktopEntry = info->isDesktopEntry();
            in.isManagedShortcut = isManagedShortcut(info);
            in.isVolume = e.isVolume;
            if(const auto& mt = info->mimeType(); mt) {
                if(mt->name()) {
                    in.mimeType = QString::fromUtf8(mt->name());
                }
                if(mt->desc()) {
                    e.mimeDesc = QString::fromUtf8(mt->desc());
                }
            }
            const StackBucketInfo bucket = StackClassifier::classifyItem(in, StackGroupBy::Kind);
            e.kindRank = bucket.stackable ? bucket.sortRank : 0;
        }
        entries.push_back(std::move(e));
    }

    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);

    const bool volumesFirst = settings.volumesFirst();
    const bool folderFirst = settings.desktopSortFolderFirst();
    const bool hiddenLast = settings.desktopSortHiddenLast();

    std::stable_sort(entries.begin(), entries.end(), [&](const CleanUpEntry& a, const CleanUpEntry& b) {
        if(volumesFirst && a.isVolume != b.isVolume) {
            return a.isVolume;
        }
        if(hiddenLast && a.isHidden != b.isHidden) {
            return !a.isHidden;
        }
        if(folderFirst && a.isDir != b.isDir) {
            return a.isDir;
        }
        switch(criterion) {
        case CleanUpCriterion::Kind:
            if(a.kindRank != b.kindRank) {
                return a.kindRank < b.kindRank;
            }
            if(const int cmp = collator.compare(a.mimeDesc, b.mimeDesc); cmp != 0) {
                return cmp < 0;
            }
            break;
        case CleanUpCriterion::DateModified:
            if(a.mtime != b.mtime) {
                return a.mtime > b.mtime;
            }
            break;
        case CleanUpCriterion::DateCreated:
            if(a.crtime != b.crtime) {
                return a.crtime > b.crtime;
            }
            break;
        case CleanUpCriterion::Size:
            if(a.size != b.size) {
                return a.size > b.size;
            }
            break;
        case CleanUpCriterion::Name:
        default:
            break;
        }
        if(const int cmp = collator.compare(a.displayName, b.displayName); cmp != 0) {
            return cmp < 0;
        }
        return a.layout.name < b.layout.name;
    });

    std::vector<LayoutItem> ordered;
    ordered.reserve(entries.size());
    for(const CleanUpEntry& e : entries) {
        ordered.push_back(e.layout);
    }

    customItemPos_ = IconLayoutEngine::computeCleanUpPositions(cfg, ordered);
    itemZOrder_.clear();
    invalidateFreeVisualOrder();
    storeCustomPos(false);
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
    if(files.size() == 1 && files.front() && proxyModel_ && proxyModel_->stacksEnabled()) {
        QString stackKey;
        if(proxyModel_->isCollapsedStackFile(files.front()->name(), &stackKey)) {
            proxyModel_->setStackExpanded(stackKey, true);
            return;
        }
    }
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
        if(auto* app = static_cast<Application*>(qApp);
           app && !screenName_.isEmpty() && app->settings().multiScreenPolicy() == MultiScreenPolicy::Independent) {
            app->screenAssignments().assignFile(name, screenName_);
        }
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
    invalidateFreeVisualOrder();
    queueRelayout(100);
}

void DesktopWindow::onRowsAboutToBeRemoved(const QModelIndex& /*parent*/, int /*start*/, int /*end*/) {
    invalidateFreeVisualOrder();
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
                itemZOrder_.erase(it->first);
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
    if(auto* app = static_cast<Application*>(qApp)) {
        app->screenAssignments().pruneMissing(XdgDir::readDesktopDir());
    }
    queueRelayout(100);
}

void DesktopWindow::onLayoutChanged() {
    invalidateFreeVisualOrder();
    queueRelayout();
}

void DesktopWindow::onModelSortFilterChanged() {
    invalidateFreeVisualOrder();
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
    const bool stacksActive = proxyModel_->stacksEnabled();
    const int rowCount = proxyModel_->rowCount();

    expandedStackVisuals_.clear();

    std::vector<LayoutItem> layoutItems;
    layoutItems.reserve(static_cast<size_t>(rowCount) + 8);
    std::vector<QModelIndex> rowIndexes;
    rowIndexes.reserve(static_cast<size_t>(rowCount) + 8);

    if(stacksActive) {
        struct ProxyRowData {
            QModelIndex index;
            std::shared_ptr<const Fm::FileInfo> info;
            LayoutItem item;
            bool isVolume = false;
            bool isManagedOrDir = false;
        };

        QHash<QString, ProxyRowData> byName;
        std::vector<ProxyRowData> volumeRows;
        std::vector<ProxyRowData> leadingStandalone;
        std::vector<ProxyRowData> trailingStandalone;

        const bool folderFirst = settings.desktopSortFolderFirst();
        for(int row = 0; row < rowCount; ++row) {
            const QModelIndex idx = proxyModel_->index(row, 0);
            auto file = proxyModel_->fileInfoFromIndex(idx);
            if(!file) {
                continue;
            }
            const std::string name = file->name();
            const QString qName = QString::fromStdString(name);
            const QVariant sizeHint = idx.data(Qt::SizeHintRole);
            const int visualWidth = sizeHint.isValid() ? sizeHint.toSize().width() : cfg.cellSize.width();
            const bool isVol = volumeForFile(file).has_value();
            const bool isManaged = isManagedShortcut(file);
            ProxyRowData data{idx, file, LayoutItem{name, visualWidth}, isVol, isManaged || file->isDir()};

            const QString sKey = proxyModel_->stackKeyForFile(name);
            if(!sKey.isEmpty()) {
                byName.insert(qName, std::move(data));
            }
            else if(volumesFirst && isVol) {
                volumeRows.push_back(std::move(data));
            }
            else if(folderFirst && (isManaged || file->isDir())) {
                leadingStandalone.push_back(std::move(data));
            }
            else {
                trailingStandalone.push_back(std::move(data));
            }
        }

        auto appendRow = [&](const ProxyRowData& d) {
            layoutItems.push_back(d.item);
            rowIndexes.push_back(d.index);
        };

        for(const ProxyRowData& d : volumeRows) {
            appendRow(d);
        }
        for(const ProxyRowData& d : leadingStandalone) {
            appendRow(d);
        }

        const StackPlan& plan = proxyModel_->stackPlan();
        for(const StackGroup& g : plan.groups) {
            if(proxyModel_->isStackExpanded(g.key)) {
                layoutItems.push_back(LayoutItem{StackClassifier::headerLayoutId(g.key), cfg.cellSize.width()});
                rowIndexes.push_back(QModelIndex());
                for(const std::string& member : g.members) {
                    const auto it = byName.constFind(QString::fromStdString(member));
                    if(it != byName.cend()) {
                        appendRow(it.value());
                    }
                }
            }
            else {
                const auto it = byName.constFind(QString::fromStdString(g.representativeFile));
                if(it != byName.cend()) {
                    appendRow(it.value());
                }
            }
        }

        for(const ProxyRowData& d : trailingStandalone) {
            appendRow(d);
        }

        LayoutConfig stackCfg = cfg;
        stackCfg.arrangeMode = ArrangeMode::KeepSorted;
        std::unordered_map<std::string, QPoint> emptyCustom;
        const auto positions = IconLayoutEngine::computeLayout(stackCfg, layoutItems, emptyCustom, false);

        for(size_t i = 0; i < layoutItems.size(); ++i) {
            if(!rowIndexes[i].isValid()) {
                continue;
            }
            const auto it = positions.find(layoutItems[i].name);
            if(it == positions.cend()) {
                continue;
            }
            const int xOffset = (cfg.cellSize.width() - layoutItems[i].visualWidth) / 2;
            listView_->setPositionForIndex(it->second + QPoint(xOffset, 0), rowIndexes[i]);
        }

        for(const StackGroup& g : plan.groups) {
            if(!proxyModel_->isStackExpanded(g.key)) {
                continue;
            }
            const auto hdrIt = positions.find(StackClassifier::headerLayoutId(g.key));
            if(hdrIt == positions.cend()) {
                continue;
            }
            ExpandedStackVisual vis;
            vis.key = g.key;
            vis.title = g.title;
            vis.count = static_cast<int>(g.members.size());
            vis.headerRect = QRect(hdrIt->second, cfg.cellSize);
            vis.memberRects.reserve(g.members.size());
            for(const std::string& member : g.members) {
                const auto mIt = positions.find(member);
                if(mIt != positions.cend()) {
                    vis.memberRects.push_back(QRect(mIt->second, cfg.cellSize));
                }
            }
            expandedStackVisuals_.push_back(std::move(vis));
        }

        if(!hoveredStackHeaderKey_.isEmpty()) {
            const bool stillExists = std::any_of(
                expandedStackVisuals_.cbegin(),
                expandedStackVisuals_.cend(),
                [this](const ExpandedStackVisual& v) { return v.key == hoveredStackHeaderKey_; });
            if(!stillExists) {
                hoveredStackHeaderKey_.clear();
                listView_->viewport()->unsetCursor();
            }
        }
    }
    else {
        if(!hoveredStackHeaderKey_.isEmpty()) {
            hoveredStackHeaderKey_.clear();
            listView_->viewport()->unsetCursor();
        }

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
    invalidateFreeVisualOrder();
    listView_->viewport()->update();
    tryStartPendingNewFolderRename();
}

QString DesktopWindow::positionsConfigFilePath() const {
    const Settings& settings = static_cast<Application*>(qApp)->settings();
    const QString key = sanitizeScreenKey(screenName_, screenIndex_);
    return QStringLiteral("%1/desktop-items-%2.conf")
        .arg(Settings::profileDir(settings.profileName(), false), key);
}

void DesktopWindow::loadItemPositions() {
    customPosStorage_.clear();
    itemZOrder_.clear();
    const QString filePath = positionsConfigFilePath();
    if(!QFile::exists(filePath)) {
        return;
    }
    QSettings file(filePath, QSettings::IniFormat);
    const QStringList names = file.childGroups();
    for(const QString& name : names) {
        file.beginGroup(name);
        const std::string key = name.toStdString();
        if(file.contains(QStringLiteral("pos"))) {
            customPosStorage_[key] = file.value(QStringLiteral("pos")).toPoint();
        }
        if(file.contains(QStringLiteral("z"))) {
            bool ok = false;
            const qulonglong zVal = file.value(QStringLiteral("z")).toULongLong(&ok);
            if(ok && zVal > 0) {
                itemZOrder_[key] = static_cast<std::uint64_t>(zVal);
            }
        }
        file.endGroup();
    }
    IconLayoutEngine::compactZOrder(itemZOrder_);
    invalidateFreeVisualOrder();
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

    // Keep z-order entries synced with stored items and densely numbered (1..N).
    for(auto it = itemZOrder_.begin(); it != itemZOrder_.end();) {
        if(!customPosStorage_.contains(it->first)) {
            it = itemZOrder_.erase(it);
        }
        else {
            ++it;
        }
    }
    IconLayoutEngine::compactZOrder(itemZOrder_);

    for(const auto& entry : customPosStorage_) {
        file.beginGroup(QString::fromStdString(entry.first));
        file.setValue(QStringLiteral("pos"), entry.second);
        const auto zIt = itemZOrder_.find(entry.first);
        if(zIt != itemZOrder_.cend() && zIt->second > 0) {
            file.setValue(QStringLiteral("z"), static_cast<qulonglong>(zIt->second));
        }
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

void DesktopWindow::captureUnpinnedPositionsToCustom(const LayoutConfig& cfg) {
    if(!proxyModel_ || !listView_ || cfg.workArea.isEmpty()) {
        return;
    }
    const int rowCount = proxyModel_->rowCount();
    for(int row = 0; row < rowCount; ++row) {
        const QModelIndex idx = proxyModel_->index(row, 0);
        const auto info = proxyModel_->fileInfoFromIndex(idx);
        if(!info || customItemPos_.contains(info->name())) {
            continue;
        }
        const QRect vr = listView_->visualRect(idx);
        if(vr.isEmpty()) {
            continue;
        }
        const int xOffset = (cfg.cellSize.width() - vr.width()) / 2;
        const QPoint cellTopLeft = vr.topLeft() - QPoint(xOffset, 0);
        customItemPos_[info->name()] = (cfg.arrangeMode == ArrangeMode::Free)
                                           ? IconLayoutEngine::clampFreePosition(cfg, cellTopLeft)
                                           : IconLayoutEngine::alignToGrid(cfg, cellTopLeft);
    }
}

void DesktopWindow::onInlineRenaming(const QString& oldName, const QString& newName) {
    const std::string oldKey = oldName.toStdString();
    const std::string newKey = newName.toStdString();
    bool changed = false;
    const auto it = customItemPos_.find(oldKey);
    if(it != customItemPos_.cend()) {
        const QPoint pos = it->second;
        customItemPos_.erase(it);
        customItemPos_[newKey] = pos;
        changed = true;
    }
    const auto zIt = itemZOrder_.find(oldKey);
    if(zIt != itemZOrder_.cend()) {
        const std::uint64_t zVal = zIt->second;
        itemZOrder_.erase(zIt);
        itemZOrder_[newKey] = zVal;
        changed = true;
    }
    if(delegate_) {
        delegate_->invalidateTagCacheForFile(oldName);
        delegate_->invalidateTagCacheForFile(newName);
    }
    if(auto* app = static_cast<Application*>(qApp)) {
        app->screenAssignments().renameFile(oldName, newName);
    }
    if(changed) {
        if(delegate_) {
            delegate_->invalidateIconCacheForFile(oldName);
            delegate_->invalidateIconCacheForFile(newName);
        }
        invalidateFreeVisualOrder();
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
        if(info && !volumeForFile(info).has_value()
           && !(proxyModel_ && proxyModel_->isCollapsedStackFile(info->name()))) {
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
            if(volumeForFile(info).has_value()
               || (info && proxyModel_ && proxyModel_->isCollapsedStackFile(info->name()))) {
                return;
            }
            listView_->edit(cur);
            return;
        }
    }
    const auto files = selectedFiles();
    for(const auto& info : files) {
        if(volumeForFile(info).has_value()
           || (info && proxyModel_ && proxyModel_->isCollapsedStackFile(info->name()))) {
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
                if((k == Qt::Key_Return || k == Qt::Key_Enter) && selectedIndexes().size() == 1) {
                    const QModelIndex selIdx = selectedIndexes().constFirst();
                    if(proxyModel_ && proxyModel_->isCollapsedStackIndex(selIdx)) {
                        const QString sKey = selIdx.data(DesktopStackProxyModel::StackKeyRole).toString();
                        proxyModel_->setStackExpanded(sKey, true);
                        return true;
                    }
                    if(settings.returnKeyRenames()) {
                        onRenameActivated();
                        return true;
                    }
                }
                if(k == Qt::Key_Escape && proxyModel_ && proxyModel_->hasExpandedStacks()
                   && !(quickLookDialog_ && quickLookDialog_->isVisible())) {
                    const QModelIndex cur = listView_->currentIndex();
                    const QString curStackKey = cur.isValid()
                                                    ? cur.data(DesktopStackProxyModel::StackKeyRole).toString()
                                                    : QString();
                    if(!curStackKey.isEmpty() && proxyModel_->isStackExpanded(curStackKey)) {
                        proxyModel_->setStackExpanded(curStackKey, false);
                    }
                    else {
                        proxyModel_->collapseAllStacks();
                    }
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
        const bool freeMode = isFreePlacementActive();
        switch(event->type()) {
        case QEvent::Paint:
            if(freeMode) {
                auto* pe = static_cast<QPaintEvent*>(event);
                QPainter painter(listView_->viewport());
                paintFreePlacementItems(&painter, pe->region());
                paintDropIndicator(&painter);
                if(freeMarqueeActive_ && !freeMarqueeRect_.isNull()) {
                    QStyleOptionRubberBand rbOpt;
                    rbOpt.initFrom(listView_->viewport());
                    rbOpt.shape = QRubberBand::Rectangle;
                    rbOpt.opaque = false;
                    rbOpt.rect = freeMarqueeRect_;
                    style()->drawControl(QStyle::CE_RubberBand, &rbOpt, &painter, listView_);
                }
                return true;
            }
            paintExpandedStacks();
            paintDropIndicator();
            break;
        case QEvent::MouseButtonPress: {
            if(const std::uint32_t serial = DesktopSurface::lastInputSerial(windowHandle()); serial != 0) {
                dragStartInputSerial_ = serial;
            }
            auto* me = static_cast<QMouseEvent*>(event);
            const QPoint pt = me->position().toPoint();
            if(freeMode) {
                if(delegate_ && delegate_->hasEditor()) {
                    return false;
                }
                const Settings& settings = static_cast<Application*>(qApp)->settings();
                const QModelIndex hit = freeModeIndexAt(pt);
                freeDragCandidateIndex_ = QPersistentModelIndex();
                freeDeferSingleSelect_ = false;
                freeMarqueeActive_ = false;
                freeMarqueeRect_ = QRect();
                hasDragGrabOffset_ = false;

                if(me->button() == Qt::LeftButton) {
                    freePressPos_ = pt;
                    freePressModifiers_ = me->modifiers();
                    listView_->setFocus(Qt::MouseFocusReason);

                    if(hit.isValid()) {
                        dragGrabOffset_ = pt - listView_->visualRect(hit).topLeft();
                        hasDragGrabOffset_ = true;
                        freeDragCandidateIndex_ = QPersistentModelIndex(hit);

                        if(QItemSelectionModel* selModel = selectionModel()) {
                            if(me->modifiers().testFlag(Qt::ControlModifier)) {
                                selModel->setCurrentIndex(hit, QItemSelectionModel::Toggle);
                                cancelPendingLabelRename();
                            }
                            else if(me->modifiers().testFlag(Qt::ShiftModifier)) {
                                selModel->setCurrentIndex(hit, QItemSelectionModel::Select);
                                cancelPendingLabelRename();
                            }
                            else if(selModel->isSelected(hit)) {
                                // Keep multi-selection intact for dragging; defer narrowing or label rename to release.
                                selModel->setCurrentIndex(hit, QItemSelectionModel::Current);
                                freeDeferSingleSelect_ = true;
                            }
                            else {
                                selModel->setCurrentIndex(hit, QItemSelectionModel::ClearAndSelect);
                                cancelPendingLabelRename();
                            }
                        }
                        return true;
                    }

                    cancelPendingLabelRename();
                    if(QItemSelectionModel* selModel = selectionModel()) {
                        const bool additive = me->modifiers().testFlag(Qt::ControlModifier)
                                              || me->modifiers().testFlag(Qt::ShiftModifier);
                        freeMarqueeBaseSelection_ = additive ? selModel->selection() : QItemSelection();
                        if(!additive) {
                            selModel->clearSelection();
                        }
                    }
                    freeMarqueeActive_ = true;
                    freeMarqueeRect_ = QRect(pt, pt);
                    return true;
                }

                if(me->button() == Qt::RightButton) {
                    cancelPendingLabelRename();
                    listView_->setFocus(Qt::MouseFocusReason);
                    const bool forceFolderMenu = settings.ctrlRightClick() && me->modifiers().testFlag(Qt::ControlModifier);
                    if(hit.isValid() && !forceFolderMenu) {
                        if(QItemSelectionModel* selModel = selectionModel(); selModel && !selModel->isSelected(hit)) {
                            selModel->setCurrentIndex(hit, QItemSelectionModel::ClearAndSelect);
                        }
                    }
                    else if(QItemSelectionModel* selModel = selectionModel()) {
                        selModel->clearSelection();
                    }
                    return true;
                }

                if(me->button() == Qt::MiddleButton) {
                    cancelPendingLabelRename();
                    if(hit.isValid() && proxyModel_) {
                        onFileClicked(Fm::FolderView::MiddleClick, proxyModel_->fileInfoFromIndex(hit));
                        return true;
                    }
                }
                break;
            }

            pressedStackHeaderKey_.clear();
            pendingExpandStackKey_.clear();
            hasDragGrabOffset_ = false;

            if(me->button() == Qt::LeftButton && me->modifiers() == Qt::NoModifier) {
                const QString hdrKey = expandedStackHeaderAt(pt);
                if(!hdrKey.isEmpty()) {
                    cancelPendingLabelRename();
                    pressedStackHeaderKey_ = hdrKey;
                    stackPressPos_ = pt;
                    return true;
                }

                const QModelIndex hitIdx = listView_->indexAt(pt);
                if(hitIdx.isValid()) {
                    dragGrabOffset_ = pt - listView_->visualRect(hitIdx).topLeft();
                    hasDragGrabOffset_ = true;

                    if(proxyModel_ && proxyModel_->isCollapsedStackIndex(hitIdx)) {
                        cancelPendingLabelRename();
                        pendingExpandStackKey_ = hitIdx.data(DesktopStackProxyModel::StackKeyRole).toString();
                        stackPressPos_ = pt;
                        break;
                    }
                }
            }

            const Settings& settings = static_cast<Application*>(qApp)->settings();
            const bool editing = (delegate_ && delegate_->hasEditor());
            if(me->button() == Qt::LeftButton
               && me->modifiers() == Qt::NoModifier
               && !editing
               && settings.clickLabelToRename()
               && delegate_) {
                const QModelIndex idx = listView_->indexAt(pt);
                const QModelIndexList sel = selectedIndexes();
                if(idx.isValid()
                   && sel.size() == 1
                   && sel.constFirst() == idx
                   && !(proxyModel_ && proxyModel_->isCollapsedStackIndex(idx))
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
            auto* me = static_cast<QMouseEvent*>(event);
            const QPoint pt = me->position().toPoint();
            if(freeMode) {
                if(freeMarqueeActive_ && (me->buttons() & Qt::LeftButton)) {
                    const QRect prevRect = freeMarqueeRect_;
                    freeMarqueeRect_ = QRect(freePressPos_, pt).normalized();
                    updateFreeMarqueeSelection(freeMarqueeRect_);
                    updateViewportForRect(prevRect.united(freeMarqueeRect_));
                    return true;
                }
                if(freeDragCandidateIndex_.isValid() && (me->buttons() & Qt::LeftButton)) {
                    if((pt - freePressPos_).manhattanLength() >= QApplication::startDragDistance()) {
                        const QModelIndex dragIdx = freeDragCandidateIndex_;
                        freeDragCandidateIndex_ = QPersistentModelIndex();
                        freeDeferSingleSelect_ = false;
                        cancelPendingLabelRename();
                        startFreeDrag(dragIdx);
                        return true;
                    }
                    return true;
                }
                const QModelIndex nextHover = freeModeIndexAt(pt);
                if(nextHover != hoveredFreeIndex_) {
                    QRect dirty;
                    if(hoveredFreeIndex_.isValid()) {
                        dirty = listView_->visualRect(hoveredFreeIndex_);
                    }
                    if(nextHover.isValid()) {
                        const QRect nr = listView_->visualRect(nextHover);
                        dirty = dirty.isNull() ? nr : dirty.united(nr);
                    }
                    hoveredFreeIndex_ = QPersistentModelIndex(nextHover);
                    updateViewportForRect(dirty);
                }
                return true;
            }
            if(!expandedStackVisuals_.isEmpty()) {
                const QString nextHover = expandedStackHeaderAt(pt);
                if(nextHover != hoveredStackHeaderKey_) {
                    hoveredStackHeaderKey_ = nextHover;
                    if(hoveredStackHeaderKey_.isEmpty()) {
                        listView_->viewport()->unsetCursor();
                    }
                    else {
                        listView_->viewport()->setCursor(Qt::PointingHandCursor);
                    }
                    listView_->viewport()->update();
                }
            }
            if(!pressedStackHeaderKey_.isEmpty()
               && (pt - stackPressPos_).manhattanLength() > QApplication::startDragDistance()) {
                pressedStackHeaderKey_.clear();
            }
            if(!pendingExpandStackKey_.isEmpty()
               && (pt - stackPressPos_).manhattanLength() > QApplication::startDragDistance()) {
                pendingExpandStackKey_.clear();
            }
            if(pendingRenameIndex_.isValid()) {
                if((pt - labelPressPos_).manhattanLength() > QApplication::startDragDistance()) {
                    cancelPendingLabelRename();
                }
            }
            break;
        }
        case QEvent::Leave:
            if(hoveredFreeIndex_.isValid()) {
                const QRect oldRect = listView_->visualRect(hoveredFreeIndex_);
                hoveredFreeIndex_ = QPersistentModelIndex();
                updateViewportForRect(oldRect);
            }
            if(!hoveredStackHeaderKey_.isEmpty()) {
                hoveredStackHeaderKey_.clear();
                listView_->viewport()->unsetCursor();
                listView_->viewport()->update();
            }
            break;
        case QEvent::MouseButtonRelease: {
            auto* me = static_cast<QMouseEvent*>(event);
            const QPoint pt = me->position().toPoint();
            if(freeMode && me->button() == Qt::LeftButton) {
                hasDragGrabOffset_ = false;
                if(freeMarqueeActive_) {
                    const QRect prevRect = freeMarqueeRect_;
                    freeMarqueeActive_ = false;
                    freeMarqueeRect_ = QRect();
                    freeMarqueeBaseSelection_.clear();
                    updateViewportForRect(prevRect);
                    return true;
                }
                if(freeDragCandidateIndex_.isValid()) {
                    const QModelIndex clicked = freeDragCandidateIndex_;
                    const bool wasDeferred = freeDeferSingleSelect_;
                    const Qt::KeyboardModifiers mods = freePressModifiers_;
                    freeDragCandidateIndex_ = QPersistentModelIndex();
                    freeDeferSingleSelect_ = false;

                    const Settings& settings = static_cast<Application*>(qApp)->settings();
                    if(wasDeferred && mods == Qt::NoModifier) {
                        const QModelIndexList sel = selectedIndexes();
                        if(sel.size() > 1 && selectionModel()) {
                            selectionModel()->setCurrentIndex(clicked, QItemSelectionModel::ClearAndSelect);
                            cancelPendingLabelRename();
                        }
                        else if(settings.singleClick() && proxyModel_) {
                            onFileClicked(Fm::FolderView::ActivatedClick, proxyModel_->fileInfoFromIndex(clicked));
                        }
                        else if(settings.clickLabelToRename()
                                && delegate_
                                && !delegate_->hasEditor()
                                && sel.size() == 1
                                && sel.constFirst() == clicked
                                && !(proxyModel_ && volumeForFile(proxyModel_->fileInfoFromIndex(clicked)).has_value())
                                && delegate_->isPointOnLabel(listView_->visualRect(clicked), font(), clicked, pt)) {
                            pendingRenameIndex_ = QPersistentModelIndex(clicked);
                            labelPressPos_ = pt;
                            const int delay = std::max(320, QApplication::doubleClickInterval() + 40);
                            labelRenameTimer_->start(delay);
                        }
                    }
                    else if(settings.singleClick() && mods == Qt::NoModifier && proxyModel_) {
                        if(freeModeIndexAt(pt) == clicked) {
                            onFileClicked(Fm::FolderView::ActivatedClick, proxyModel_->fileInfoFromIndex(clicked));
                        }
                    }
                    return true;
                }
                return true;
            }
            hasDragGrabOffset_ = false;
            if(me->button() == Qt::LeftButton && !pressedStackHeaderKey_.isEmpty()) {
                const QString key = pressedStackHeaderKey_;
                pressedStackHeaderKey_.clear();
                if(expandedStackHeaderAt(pt) == key && proxyModel_) {
                    proxyModel_->setStackExpanded(key, false);
                }
                return true;
            }
            if(me->button() == Qt::LeftButton && !pendingExpandStackKey_.isEmpty()) {
                const QString key = pendingExpandStackKey_;
                pendingExpandStackKey_.clear();
                const QModelIndex relIdx = listView_->indexAt(pt);
                if(proxyModel_ && relIdx.isValid() && proxyModel_->isCollapsedStackIndex(relIdx)
                   && relIdx.data(DesktopStackProxyModel::StackKeyRole).toString() == key
                   && (pt - stackPressPos_).manhattanLength() <= QApplication::startDragDistance()) {
                    proxyModel_->setStackExpanded(key, true);
                    cancelPendingLabelRename();
                    break;
                }
            }
            if(me->button() == Qt::LeftButton && pendingRenameIndex_.isValid() && delegate_) {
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
        case QEvent::ContextMenu: {
            cancelPendingLabelRename();
            auto* ce = static_cast<QContextMenuEvent*>(event);
            if(freeMode) {
                const Settings& settings = static_cast<Application*>(qApp)->settings();
                const bool forceFolderMenu = settings.ctrlRightClick() && ce->modifiers().testFlag(Qt::ControlModifier);
                QModelIndex hit;
                if(!forceFolderMenu) {
                    hit = (ce->reason() == QContextMenuEvent::Keyboard)
                              ? listView_->currentIndex()
                              : freeModeIndexAt(ce->pos());
                }
                if(hit.isValid() && proxyModel_) {
                    if(QItemSelectionModel* selModel = selectionModel(); selModel && !selModel->isSelected(hit)) {
                        selModel->setCurrentIndex(hit, QItemSelectionModel::ClearAndSelect);
                    }
                    onFileClicked(Fm::FolderView::ContextMenuClick, proxyModel_->fileInfoFromIndex(hit));
                }
                else {
                    onFileClicked(Fm::FolderView::ContextMenuClick, nullptr);
                }
                return true;
            }
            const QString hdrKey = expandedStackHeaderAt(ce->pos());
            if(!hdrKey.isEmpty() && proxyModel_) {
                if(const auto group = proxyModel_->groupForKey(hdrKey); group.has_value()) {
                    showStackContextMenu(*group, true);
                    return true;
                }
            }
            break;
        }
        case QEvent::MouseButtonDblClick: {
            cancelPendingLabelRename();
            pendingExpandStackKey_.clear();
            pressedStackHeaderKey_.clear();
            if(freeMode) {
                auto* me = static_cast<QMouseEvent*>(event);
                if(me->button() == Qt::LeftButton) {
                    freeDragCandidateIndex_ = QPersistentModelIndex();
                    freeDeferSingleSelect_ = false;
                    freeMarqueeActive_ = false;
                    freeMarqueeRect_ = QRect();
                    const QModelIndex hit = freeModeIndexAt(me->position().toPoint());
                    if(hit.isValid() && proxyModel_) {
                        if(QItemSelectionModel* selModel = selectionModel(); selModel && !selModel->isSelected(hit)) {
                            selModel->setCurrentIndex(hit, QItemSelectionModel::ClearAndSelect);
                        }
                        onFileClicked(Fm::FolderView::ActivatedClick, proxyModel_->fileInfoFromIndex(hit));
                    }
                    return true;
                }
            }
            break;
        }
        case QEvent::DragEnter:
            if(const std::uint32_t serial = DesktopSurface::lastInputSerial(windowHandle()); serial != 0) {
                dragStartInputSerial_ = serial;
            }
            cancelPendingLabelRename();
            pendingExpandStackKey_.clear();
            pressedStackHeaderKey_.clear();
            break;
        case QEvent::Wheel:
            cancelPendingLabelRename();
            return true;
        case QEvent::DragLeave: {
            cancelSpringLoad();
            const QRect prevDrop = dropRect_;
            dropRect_ = QRect();
            updateViewportForRect(prevDrop);
            break;
        }
        case QEvent::ToolTip: {
            if(static_cast<Application*>(qApp)->settings().desktopNoTooltip()) {
                return true;
            }
            if(freeMode) {
                auto* he = static_cast<QHelpEvent*>(event);
                const QModelIndex hit = freeModeIndexAt(he->pos());
                if(hit.isValid()) {
                    const QString tip = hit.data(Qt::ToolTipRole).toString();
                    QToolTip::showText(he->globalPos(), tip, listView_->viewport());
                }
                else {
                    QToolTip::hideText();
                }
                return true;
            }
            break;
        }
        default:
            break;
        }
    }
    return Fm::FolderView::eventFilter(watched, event);
}

void DesktopWindow::childDragMoveEvent(QDragMoveEvent* e) {
    const LayoutConfig cfg = buildLayoutConfig(getDesktopScreen());
    const bool freePlacement = isFreePlacementActive();
    auto* app = static_cast<Application*>(qApp);
    DesktopWindow* sourceWin = app ? app->desktopWindowForView(e->source()) : nullptr;
    const bool crossScreenInternal = (sourceWin && sourceWin != this);

    bool isTrash = false;
    bool dragOnSelf = false;
    std::optional<Qt::DropAction> targetAction;
    const QRect oldDropRect = dropRect_;
    dropRect_ = QRect();

    const QModelIndex dropIndex = indexForPos(&isTrash, e->position().toPoint(), cfg);
    if(dropIndex.isValid()) {
        if(e->source() == listView_ && e->modifiers() == Qt::NoModifier) {
            const QModelIndex curIdx = listView_->currentIndex();
            dragOnSelf = (curIdx.isValid() && curIdx == dropIndex)
                         || (selectionModel() && selectionModel()->isSelected(dropIndex));
        }
        if(!dragOnSelf) {
            if(isTrash) {
                dropRect_ = listView_->rectForIndex(dropIndex);
                targetAction = fileDropAction(*e, FileDropTarget::Trash);
            }
            else if(dropIndex.model()) {
                const QVariant data = dropIndex.model()->data(dropIndex, Fm::FolderModel::Role::FileInfoRole);
                const auto info = data.value<std::shared_ptr<const Fm::FileInfo>>();
                if(volumeForFile(info).has_value()) {
                    dropRect_ = listView_->rectForIndex(dropIndex);
                    targetAction = fileDropAction(*e, FileDropTarget::Volume);
                }
                else if(info && info->isDir()) {
                    dropRect_ = listView_->rectForIndex(dropIndex);
                    if(freePlacement) {
                        targetAction = info->isWritableDirectory() && info->isWritable()
                                           ? fileDropAction(*e, FileDropTarget::Folder)
                                           : Qt::IgnoreAction;
                    }
                }
            }
        }
    }

    if(targetAction) {
        respondToDrop(e, *targetAction);
        if(*targetAction == Qt::IgnoreAction) {
            dropRect_ = QRect();
        }
    }
    else if(e->modifiers() == Qt::NoModifier && (crossScreenInternal || (freePlacement && e->source() == listView_))) {
        respondToDrop(e, moveDropAction(*e));
    }

    updateSpringLoadTarget(dropIndex, isTrash, dragOnSelf || targetAction == Qt::IgnoreAction);

    if(oldDropRect != dropRect_) {
        updateViewportForRect(oldDropRect.isNull() ? dropRect_ : (dropRect_.isNull() ? oldDropRect : oldDropRect.united(dropRect_)));
    }
}

QString DesktopWindow::expandedStackHeaderAt(const QPoint& pos) const {
    for(const ExpandedStackVisual& vis : expandedStackVisuals_) {
        if(vis.headerRect.contains(pos)) {
            return vis.key;
        }
    }
    return QString();
}

void DesktopWindow::paintExpandedStacks() {
    if(expandedStackVisuals_.isEmpty() || !delegate_ || !listView_ || !listView_->viewport()) {
        return;
    }
    const DesktopTheme& theme = delegate_->theme();
    const qreal padX = 2.5;
    const qreal padY = std::max<qreal>(2.5, listView_->spacing() * 0.5 + 1.5);
    const qreal haloRadius = 12.0;

    QPainter painter(listView_->viewport());
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QColor haloFill = theme.isDark ? QColor(24, 28, 38, 72) : QColor(255, 255, 255, 62);
    const QColor haloBorder = theme.isDark ? QColor(255, 255, 255, 42) : QColor(255, 255, 255, 118);

    for(const ExpandedStackVisual& vis : expandedStackVisuals_) {
        QPainterPath halo;
        halo.setFillRule(Qt::WindingFill);
        halo.addRoundedRect(QRectF(vis.headerRect).adjusted(-padX, -padY, padX, padY), haloRadius, haloRadius);
        for(const QRect& mr : vis.memberRects) {
            QPainterPath cellPath;
            cellPath.addRoundedRect(QRectF(mr).adjusted(-padX, -padY, padX, padY), haloRadius, haloRadius);
            halo = halo.united(cellPath);
        }

        painter.save();
        painter.setBrush(haloFill);
        painter.setPen(QPen(haloBorder, 1.0));
        painter.drawPath(halo);
        painter.restore();

        delegate_->paintExpandedStackHeader(
            &painter,
            vis.headerRect,
            font(),
            vis.title,
            vis.count,
            vis.key == hoveredStackHeaderKey_);
    }
}

bool DesktopWindow::isFreePlacementActive() const {
    if(desktopHideItems_ || !proxyModel_ || proxyModel_->stacksEnabled()) {
        return false;
    }
    const auto* app = static_cast<Application*>(qApp);
    return app && app->settings().arrangeMode() == ArrangeMode::Free;
}

void DesktopWindow::invalidateFreeVisualOrder() {
    freeVisualOrderDirty_ = true;
}

void DesktopWindow::updateViewportForRect(const QRect& rect) {
    if(!rect.isNull() && !rect.isEmpty() && listView_ && listView_->viewport()) {
        const int pad = (delegate_ && delegate_->labelBackdropStyle() == LabelBackdropStyle::Halo)
                            ? std::max(kDirtyPadPx, delegate_->haloRadius() + 4)
                            : kDirtyPadPx;
        listView_->viewport()->update(rect.adjusted(-pad, -pad, pad, pad));
    }
}

void DesktopWindow::updateViewportForIndexes(const QModelIndexList& indexes) {
    if(indexes.isEmpty() || !listView_ || !listView_->viewport()) {
        return;
    }
    const int pad = (delegate_ && delegate_->labelBackdropStyle() == LabelBackdropStyle::Halo)
                        ? std::max(kDirtyPadPx, delegate_->haloRadius() + 4)
                        : kDirtyPadPx;
    QRegion dirty;
    for(const QModelIndex& idx : indexes) {
        if(!idx.isValid() || idx.column() != 0) {
            continue;
        }
        const QRect vr = listView_->visualRect(idx);
        if(!vr.isEmpty()) {
            dirty += vr.adjusted(-pad, -pad, pad, pad);
        }
    }
    if(!dirty.isEmpty()) {
        listView_->viewport()->update(dirty);
    }
}

const std::vector<int>& DesktopWindow::freeModeVisualOrder() const {
    if(!freeVisualOrderDirty_) {
        return freeVisualOrderCache_;
    }
    freeVisualOrderCache_.clear();
    freeVisualOrderDirty_ = false;
    if(!proxyModel_) {
        return freeVisualOrderCache_;
    }
    const int rowCount = proxyModel_->rowCount();
    std::vector<std::string> rowNames;
    rowNames.reserve(static_cast<size_t>(rowCount));
    std::unordered_set<std::string> selectedNames;
    QItemSelectionModel* selModel = selectionModel();

    for(int r = 0; r < rowCount; ++r) {
        const QModelIndex idx = proxyModel_->index(r, 0);
        const auto info = proxyModel_->fileInfoFromIndex(idx);
        const std::string name = info ? info->name() : std::string();
        if(selModel && selModel->isSelected(idx) && !name.empty()) {
            selectedNames.insert(name);
        }
        rowNames.push_back(name);
    }
    freeVisualOrderCache_ = IconLayoutEngine::computeVisualOrder(rowNames, itemZOrder_, selectedNames);
    return freeVisualOrderCache_;
}

QModelIndex DesktopWindow::freeModeIndexAt(const QPoint& pos) const {
    if(!proxyModel_ || !listView_) {
        return QModelIndex();
    }
    const std::vector<int>& order = freeModeVisualOrder();
    if(!delegate_) {
        for(auto it = order.rbegin(); it != order.rend(); ++it) {
            const QModelIndex idx = proxyModel_->index(*it, 0);
            if(listView_->visualRect(idx).contains(pos)) {
                return idx;
            }
        }
        return QModelIndex();
    }

    const QFont viewFont = listView_->font();
    // Pass 1: strict tight non-transparent icon bounds + individual label line pills so partially
    // exposed icons peeking beneath another icon's transparent margin remain selectable.
    for(auto it = order.rbegin(); it != order.rend(); ++it) {
        const QModelIndex idx = proxyModel_->index(*it, 0);
        const QRect vr = listView_->visualRect(idx);
        if(vr.contains(pos) && delegate_->isPointOnItem(vr, viewFont, idx, pos, true)) {
            return idx;
        }
    }
    // Pass 2: forgiving backing plate + narrow icon-label seam for isolated edges.
    for(auto it = order.rbegin(); it != order.rend(); ++it) {
        const QModelIndex idx = proxyModel_->index(*it, 0);
        const QRect vr = listView_->visualRect(idx);
        if(vr.contains(pos) && delegate_->isPointOnItem(vr, viewFont, idx, pos, false)) {
            return idx;
        }
    }
    return QModelIndex();
}

QPixmap DesktopWindow::renderFreeDragPixmap(
    const QModelIndexList& selected,
    const QModelIndex& primaryIdx,
    const QPoint& pressPos,
    QPoint* outHotSpot) const {

    if(outHotSpot) {
        *outHotSpot = QPoint(0, 0);
    }
    if(selected.isEmpty() || !listView_ || !delegate_ || !proxyModel_) {
        return QPixmap();
    }

    const qreal dpr = std::max<qreal>(1.0, devicePixelRatioF());
    QStyleOptionViewItem baseOpt;
    baseOpt.initFrom(listView_);
    baseOpt.font = listView_->font();
    baseOpt.fontMetrics = QFontMetrics(baseOpt.font);
    baseOpt.palette = listView_->palette();
    baseOpt.decorationSize = listView_->iconSize();
    baseOpt.decorationPosition = QStyleOptionViewItem::Top;
    baseOpt.decorationAlignment = Qt::AlignCenter;
    baseOpt.displayAlignment = Qt::AlignCenter;
    baseOpt.showDecorationSelected = true;
    baseOpt.widget = listView_;
    baseOpt.locale = listView_->locale();
    baseOpt.direction = listView_->layoutDirection();
    baseOpt.state = QStyle::State_Enabled | QStyle::State_Active | QStyle::State_Selected;

    QRect unionRect;
    std::unordered_set<int> selectedRows;
    selectedRows.reserve(static_cast<size_t>(selected.size()));
    for(const QModelIndex& idx : selected) {
        if(!idx.isValid() || idx.column() != 0) {
            continue;
        }
        const QRect vr = listView_->visualRect(idx);
        if(!vr.isEmpty()) {
            unionRect = unionRect.isNull() ? vr : unionRect.united(vr);
            selectedRows.insert(idx.row());
        }
    }
    if(unionRect.isEmpty() || selectedRows.empty()) {
        return QPixmap();
    }

    // Small/clustered selections render at exact 1:1 relative geometry with pixel-locked hotspot
    // so Wayland compositor hardware-composites the floating icons smoothly at native frame rate.
    if(unionRect.width() <= kMaxFullDragPixmapExtent
       && unionRect.height() <= kMaxFullDragPixmapExtent
       && static_cast<int>(selectedRows.size()) <= kMaxFullDragPixmapItems) {
        const QRect padded = unionRect.adjusted(-2, -2, 2, 2);
        QPixmap pm(
            std::max(1, static_cast<int>(std::ceil(padded.width() * dpr))),
            std::max(1, static_cast<int>(std::ceil(padded.height() * dpr))));
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);

        QPainter painter(&pm);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter.setOpacity(0.88);
        painter.translate(-padded.topLeft());

        const std::vector<int>& order = freeModeVisualOrder();
        for(int row : order) {
            if(!selectedRows.contains(row)) {
                continue;
            }
            const QModelIndex idx = proxyModel_->index(row, 0);
            QStyleOptionViewItem opt = baseOpt;
            opt.rect = listView_->visualRect(idx);
            delegate_->paint(&painter, opt, idx);
        }
        painter.end();

        if(outHotSpot) {
            const QPoint raw = pressPos - padded.topLeft();
            *outHotSpot = QPoint(
                std::clamp(raw.x(), 0, std::max(0, padded.width() - 1)),
                std::clamp(raw.y(), 0, std::max(0, padded.height() - 1)));
        }
        return pm;
    }

    // Wide or large multi-selections render as a compact macOS-style fanned cluster + count badge
    // to avoid uploading giant full-screen SHM drag buffers.
    const QModelIndex frontIdx = primaryIdx.isValid() ? primaryIdx : selected.constFirst();
    const QRect frontRect = listView_->visualRect(frontIdx);
    const QSize cellSz = frontRect.isEmpty() ? delegate_->computeCellSize(listView_->font()) : frontRect.size();
    constexpr int kPad = 14;
    const QSize logicalSz(cellSz.width() + kPad * 2, cellSz.height() + kPad * 2);

    QPixmap pm(
        std::max(1, static_cast<int>(std::ceil(logicalSz.width() * dpr))),
        std::max(1, static_cast<int>(std::ceil(logicalSz.height() * dpr))));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);

    QModelIndexList layers;
    layers.append(frontIdx);
    for(const QModelIndex& idx : selected) {
        if(idx.isValid() && idx.column() == 0 && idx != frontIdx) {
            layers.append(idx);
            if(layers.size() >= 3) {
                break;
            }
        }
    }

    static constexpr qreal kAngles[3] = {0.0, 6.0, -6.5};
    static constexpr qreal kDx[3] = {0.0, 5.0, -5.0};
    static constexpr qreal kDy[3] = {0.0, -3.0, -5.0};
    static constexpr qreal kAlpha[3] = {0.92, 0.72, 0.56};

    QPainter painter(&pm);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QPointF center(logicalSz.width() * 0.5, logicalSz.height() * 0.5);
    const QRect localCell(0, 0, cellSz.width(), cellSz.height());

    for(int i = layers.size() - 1; i >= 0; --i) {
        painter.save();
        painter.setOpacity(kAlpha[i]);
        painter.translate(center.x() + kDx[i], center.y() + kDy[i]);
        painter.rotate(kAngles[i]);
        painter.translate(-cellSz.width() * 0.5, -cellSz.height() * 0.5);
        QStyleOptionViewItem opt = baseOpt;
        opt.rect = localCell;
        delegate_->paint(&painter, opt, layers.at(i));
        painter.restore();
    }

    const QRectF badgeBounds(kPad, kPad, cellSz.width(), cellSz.height());
    delegate_->drawCountBadge(&painter, badgeBounds, static_cast<int>(selectedRows.size()), true);
    painter.end();

    if(outHotSpot) {
        const QPoint rel = frontRect.isEmpty() ? QPoint(cellSz.width() / 2, cellSz.height() / 2)
                                               : (pressPos - frontRect.topLeft());
        *outHotSpot = QPoint(
            std::clamp(rel.x() + kPad, 0, std::max(0, logicalSz.width() - 1)),
            std::clamp(rel.y() + kPad, 0, std::max(0, logicalSz.height() - 1)));
    }
    return pm;
}

void DesktopWindow::startFreeDrag(const QModelIndex& primaryIdx) {
    if(!listView_ || !proxyModel_ || !primaryIdx.isValid()) {
        hasDragGrabOffset_ = false;
        return;
    }
    if(const std::uint32_t serial = DesktopSurface::lastInputSerial(windowHandle()); serial != 0) {
        dragStartInputSerial_ = serial;
    }

    if(QItemSelectionModel* selModel = selectionModel()) {
        if(!selModel->isSelected(primaryIdx)) {
            selModel->setCurrentIndex(primaryIdx, QItemSelectionModel::ClearAndSelect);
        }
        else {
            selModel->setCurrentIndex(primaryIdx, QItemSelectionModel::Current);
        }
    }

    QModelIndexList selected;
    for(const QModelIndex& idx : selectedIndexes()) {
        if(idx.isValid() && idx.column() == 0) {
            selected.append(idx);
        }
    }
    if(selected.isEmpty()) {
        selected.append(primaryIdx);
    }

    QMimeData* mime = proxyModel_->mimeData(selected);
    if(!mime) {
        mime = new QMimeData();
    }
    mime->setData(QLatin1String(kInternalDragMimeType), QByteArrayLiteral("1"));

    QPoint hotSpot;
    const QPixmap dragPixmap = renderFreeDragPixmap(selected, primaryIdx, freePressPos_, &hotSpot);

    freeDraggedNames_.clear();
    freeDraggedNames_.reserve(static_cast<size_t>(selected.size()));
    QRect draggedUnion;
    for(const QModelIndex& idx : std::as_const(selected)) {
        if(const auto info = proxyModel_->fileInfoFromIndex(idx)) {
            freeDraggedNames_.insert(info->name());
        }
        const QRect vr = listView_->visualRect(idx);
        if(!vr.isEmpty()) {
            draggedUnion = draggedUnion.isNull() ? vr : draggedUnion.united(vr);
        }
    }
    updateViewportForRect(draggedUnion);

    auto* drag = new QDrag(listView_);
    drag->setMimeData(mime);
    if(!dragPixmap.isNull()) {
        drag->setPixmap(dragPixmap);
        drag->setHotSpot(hotSpot);
    }

    const QPointer<DesktopWindow> guard(this);
    drag->exec(Qt::CopyAction | Qt::MoveAction | Qt::LinkAction, Qt::MoveAction);
    if(!guard) {
        return;
    }

    const bool hadDragged = !freeDraggedNames_.empty();
    freeDraggedNames_.clear();
    hasDragGrabOffset_ = false;
    freeDeferSingleSelect_ = false;
    freeDragCandidateIndex_ = QPersistentModelIndex();
    if(hadDragged) {
        updateViewportForRect(draggedUnion);
    }
    cancelSpringLoad();
    dragStartInputSerial_ = 0;
    if(!dropRect_.isNull()) {
        const QRect prevDrop = dropRect_;
        dropRect_ = QRect();
        updateViewportForRect(prevDrop);
    }
}

void DesktopWindow::paintFreePlacementItems(QPainter* painter, const QRegion& dirtyRegion) {
    if(!painter || !proxyModel_ || !listView_ || !delegate_) {
        return;
    }
    const std::vector<int>& order = freeModeVisualOrder();
    QItemSelectionModel* selModel = selectionModel();
    const QModelIndex curIdx = listView_->currentIndex();
    const bool viewEnabled = listView_->isEnabled();
    const bool viewFocused = listView_->hasFocus();
    const bool windowActive = isActiveWindow() || viewFocused;
    const bool hasActiveDrag = !freeDraggedNames_.empty();

    QStyleOptionViewItem baseOpt;
    baseOpt.initFrom(listView_);
    baseOpt.font = listView_->font();
    baseOpt.fontMetrics = QFontMetrics(baseOpt.font);
    baseOpt.palette = listView_->palette();
    baseOpt.decorationSize = listView_->iconSize();
    baseOpt.decorationPosition = QStyleOptionViewItem::Top;
    baseOpt.decorationAlignment = Qt::AlignCenter;
    baseOpt.displayAlignment = Qt::AlignCenter;
    baseOpt.showDecorationSelected = true;
    baseOpt.widget = listView_;
    baseOpt.locale = listView_->locale();
    baseOpt.direction = listView_->layoutDirection();

    for(int row : order) {
        const QModelIndex idx = proxyModel_->index(row, 0);
        const QRect vr = listView_->visualRect(idx);
        if(vr.isEmpty() || (!dirtyRegion.isEmpty() && !dirtyRegion.intersects(vr))) {
            continue;
        }
        QStyleOptionViewItem opt = baseOpt;
        opt.rect = vr;
        opt.state = QStyle::State_None;
        if(viewEnabled) {
            opt.state |= QStyle::State_Enabled;
        }
        if(windowActive) {
            opt.state |= QStyle::State_Active;
        }
        if(selModel && selModel->isSelected(idx)) {
            opt.state |= QStyle::State_Selected;
        }
        if(viewFocused && curIdx == idx) {
            opt.state |= QStyle::State_HasFocus;
        }
        if(hoveredFreeIndex_.isValid() && hoveredFreeIndex_ == idx) {
            opt.state |= QStyle::State_MouseOver;
        }
        if(hasActiveDrag) {
            const auto info = proxyModel_->fileInfoFromIndex(idx);
            if(info && freeDraggedNames_.contains(info->name())) {
                painter->save();
                painter->setOpacity(0.28);
                delegate_->paint(painter, opt, idx);
                painter->restore();
                continue;
            }
        }
        delegate_->paint(painter, opt, idx);
    }
}

void DesktopWindow::updateFreeMarqueeSelection(const QRect& marqueeRect) {
    QItemSelectionModel* selModel = selectionModel();
    if(!selModel || !proxyModel_ || !listView_) {
        return;
    }
    QItemSelection hitSel;
    if(!marqueeRect.isEmpty()) {
        const int rowCount = proxyModel_->rowCount();
        const QFont viewFont = listView_->font();
        for(int r = 0; r < rowCount; ++r) {
            const QModelIndex idx = proxyModel_->index(r, 0);
            const QRect vr = listView_->visualRect(idx);
            const bool hit = delegate_
                                 ? delegate_->intersectsMarquee(vr, viewFont, idx, marqueeRect)
                                 : vr.intersects(marqueeRect);
            if(hit) {
                hitSel.select(idx, idx);
            }
        }
    }

    if(freePressModifiers_.testFlag(Qt::ControlModifier)) {
        QItemSelection combined = freeMarqueeBaseSelection_;
        combined.merge(hitSel, QItemSelectionModel::Toggle);
        selModel->select(combined, QItemSelectionModel::ClearAndSelect);
    }
    else if(freePressModifiers_.testFlag(Qt::ShiftModifier)) {
        QItemSelection combined = freeMarqueeBaseSelection_;
        combined.merge(hitSel, QItemSelectionModel::Select);
        selModel->select(combined, QItemSelectionModel::ClearAndSelect);
    }
    else {
        selModel->select(hitSel, QItemSelectionModel::ClearAndSelect);
    }
}

void DesktopWindow::resetFreeInteractionState() {
    hoveredFreeIndex_ = QPersistentModelIndex();
    freeDragCandidateIndex_ = QPersistentModelIndex();
    freeDeferSingleSelect_ = false;
    freeMarqueeActive_ = false;
    freeMarqueeRect_ = QRect();
    freeMarqueeBaseSelection_.clear();
    freeDraggedNames_.clear();
    hasDragGrabOffset_ = false;
    invalidateFreeVisualOrder();
}

void DesktopWindow::paintDropIndicator(QPainter* existingPainter) {
    if(dropRect_.isNull()) {
        return;
    }
    auto drawRing = [this](QPainter* painter) {
        const DesktopTheme& theme = delegate_ ? delegate_->theme() : static_cast<Application*>(qApp)->theme();
        const bool isSpringActive = springLoadTargetIndex_.isValid() && !springLoadedThisHover_;
        QColor fill = theme.accentColor;
        QColor border = theme.accentColor;
        qreal penWidth = 1.8;
        if(springPulseOn_) {
            fill.setAlpha(96);
            border.setAlpha(255);
            penWidth = 2.6;
        }
        else if(isSpringActive) {
            fill.setAlpha(46);
            border.setAlpha(220);
            penWidth = 2.0;
        }
        else {
            fill.setAlpha(36);
            border.setAlpha(200);
        }
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setBrush(fill);
        painter->setPen(QPen(border, penWidth));
        const QRectF r = QRectF(dropRect_).adjusted(1.5, 1.5, -1.5, -1.5);
        painter->drawRoundedRect(r, 10.0, 10.0);
        painter->restore();
    };
    if(existingPainter) {
        drawRing(existingPainter);
        return;
    }
    QPainter painter(listView_->viewport());
    drawRing(&painter);
}

void DesktopWindow::clearDropIndicator() {
    const QRect previous = std::exchange(dropRect_, QRect());
    updateViewportForRect(previous);
}

void DesktopWindow::childDropEvent(QDropEvent* e) {
    cancelSpringLoad();
    dragStartInputSerial_ = 0;
    const LayoutConfig cfg = buildLayoutConfig(getDesktopScreen());
    const QMimeData* mimeData = e->mimeData();
    const QModelIndex curIdx = listView_->currentIndex();
    auto* app = static_cast<Application*>(qApp);
    DesktopWindow* sourceWin = app ? app->desktopWindowForView(e->source()) : nullptr;
    const bool crossScreenInternal = (sourceWin && sourceWin != this);
    bool moveItem = false;

    if(crossScreenInternal && e->modifiers() == Qt::NoModifier) {
        bool targetIsTrash = false;
        const QModelIndex targetIdx = indexForPos(&targetIsTrash, e->position().toPoint(), cfg);
        bool targetIsContainer = targetIsTrash;
        if(!targetIsContainer && targetIdx.isValid() && proxyModel_) {
            if(const auto targetFile = proxyModel_->fileInfoFromIndex(targetIdx)) {
                targetIsContainer = targetFile->isDir() || volumeForFile(targetFile).has_value();
            }
        }
        if(!targetIsContainer) {
            QStringList draggedNames;
            const auto srcFiles = sourceWin->selectedFiles();
            for(const auto& item : srcFiles) {
                if(item && !(sourceWin->proxyModel_ && sourceWin->proxyModel_->isCollapsedStackFile(item->name()))) {
                    draggedNames.append(QString::fromStdString(item->name()));
                }
            }
            if(draggedNames.isEmpty() && mimeData && mimeData->hasUrls()) {
                const QString desktopClean = QDir::cleanPath(XdgDir::readDesktopDir());
                const QList<QUrl> urls = mimeData->urls();
                for(const QUrl& url : urls) {
                    if(url.isLocalFile()) {
                        const QFileInfo fi(url.toLocalFile());
                        if(QDir::cleanPath(fi.absolutePath()) == desktopClean && !fi.fileName().isEmpty()) {
                            draggedNames.append(fi.fileName());
                        }
                    }
                }
            }
            if(!draggedNames.isEmpty()) {
                const auto action = moveDropAction(*e);
                respondToDrop(e, action);
                clearDropIndicator();
                if(action == Qt::IgnoreAction) {
                    return;
                }

                const Settings& settings = app->settings();
                if(settings.multiScreenPolicy() == MultiScreenPolicy::Independent && !screenName_.isEmpty()) {
                    sourceWin->removeCustomPositionsForFiles(draggedNames);

                    if(!settings.useStacks() && cfg.arrangeMode != ArrangeMode::KeepSorted && !cfg.workArea.isEmpty()) {
                        if(cfg.arrangeMode == ArrangeMode::Free) {
                            captureUnpinnedPositionsToCustom(cfg);
                        }
                        QPoint basePos = e->position().toPoint()
                                         - QPoint(cfg.cellSize.width() / 2, cfg.cellSize.height() / 2);
                        QHash<QString, QPoint> relativeOffsets;
                        if(cfg.arrangeMode == ArrangeMode::Free && sourceWin->listView_ && sourceWin->proxyModel_) {
                            QModelIndex srcPrimary = sourceWin->listView_->currentIndex();
                            const QModelIndexList srcSel = sourceWin->selectedIndexes();
                            if(!srcPrimary.isValid() && !srcSel.isEmpty()) {
                                srcPrimary = srcSel.constFirst();
                            }
                            if(srcPrimary.isValid()) {
                                const QPoint origin = sourceWin->listView_->visualRect(srcPrimary).topLeft();
                                for(const QModelIndex& sIdx : srcSel) {
                                    if(sIdx.isValid() && sIdx.column() == 0) {
                                        if(const auto sInfo = sourceWin->proxyModel_->fileInfoFromIndex(sIdx)) {
                                            relativeOffsets.insert(
                                                QString::fromStdString(sInfo->name()),
                                                sourceWin->listView_->visualRect(sIdx).topLeft() - origin);
                                        }
                                    }
                                }
                            }
                        }
                        const QPoint freeAnchor = basePos;
                        bool reachedLastCell = false;
                        std::set<std::string> pinnedFiles;
                        if(trashMonitor_) {
                            pinnedFiles.insert("trash-can.desktop");
                        }
                        std::vector<std::string> movedStd;
                        movedStd.reserve(static_cast<size_t>(draggedNames.size()));
                        for(const QString& qName : std::as_const(draggedNames)) {
                            const std::string key = qName.toStdString();
                            QPoint pos = (cfg.arrangeMode == ArrangeMode::Free && relativeOffsets.contains(qName))
                                             ? (freeAnchor + relativeOffsets.value(qName))
                                             : basePos;
                            reachedLastCell = IconLayoutEngine::placeStickyItem(
                                cfg, key, pos, customItemPos_, reachedLastCell, pinnedFiles);
                            basePos = pos;
                            pinnedFiles.insert(key);
                            movedStd.push_back(key);
                        }
                        if(cfg.arrangeMode == ArrangeMode::Free && !movedStd.empty()) {
                            IconLayoutEngine::raiseInZOrder(itemZOrder_, movedStd);
                            invalidateFreeVisualOrder();
                        }
                        storeCustomPos();
                    }

                    app->screenAssignments().assignFiles(draggedNames, screenName_);
                }
                return;
            }
        }
    }

    if(e->source() == listView_ && e->modifiers() == Qt::NoModifier) {
        const bool isInternalDrag = mimeData->hasFormat(QStringLiteral("application/x-qabstractitemmodeldatalist"))
                                    || mimeData->hasFormat(QLatin1String(kInternalDragMimeType));
        if(isInternalDrag) {
            bool isTrash = false;
            const QModelIndex dropIndex = indexForPos(&isTrash, e->position().toPoint(), cfg);
            const bool droppedOnSelf = dropIndex.isValid()
                                       && ((curIdx.isValid() && curIdx == dropIndex)
                                           || (selectionModel() && selectionModel()->isSelected(dropIndex)));
            if(dropIndex.isValid() && curIdx.isValid() && !droppedOnSelf) {
                if(auto file = proxyModel_->fileInfoFromIndex(dropIndex)) {
                    if(!file->isDir()) {
                        if(isTrash) {
                            const auto selFiles = selectedFiles();
                            Fm::FilePathList trashPaths;
                            QStringList ejectUris;
                            for(const auto& item : selFiles) {
                                if(!item || (proxyModel_ && proxyModel_->isCollapsedStackFile(item->name()))) {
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
                            const auto action = trashPaths.empty() && ejectUris.isEmpty()
                                                    ? Qt::IgnoreAction : fileDropAction(*e, FileDropTarget::Trash);
                            respondToDrop(e, action);
                            clearDropIndicator();
                            if(action == Qt::IgnoreAction) {
                                return;
                            }
                            for(const QString& uri : std::as_const(ejectUris)) {
                                app->volumeSource().ejectOrUnmount(uri, this);
                            }
                            if(!trashPaths.empty()) {
                                Fm::FileOperation::trashFiles(trashPaths, app->settings().confirmTrash(), this);
                            }
                            return;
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
                            dropFiles(e, std::move(paths), Fm::FilePath::fromUri(vol->rootUri.toUtf8().constData()),
                                      FileDropTarget::Volume);
                            return;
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
        const auto action = moveDropAction(*e);
        respondToDrop(e, action);
        clearDropIndicator();
        if(action == Qt::IgnoreAction) {
            return;
        }
        const bool usedGrabOffset = hasDragGrabOffset_;
        const QPoint grabOffset = dragGrabOffset_;
        hasDragGrabOffset_ = false;

        if((proxyModel_ && proxyModel_->stacksEnabled()) || cfg.arrangeMode == ArrangeMode::KeepSorted) {
            queueRelayout();
            return;
        }

        if(cfg.arrangeMode == ArrangeMode::Free) {
            // Preserve current visual positions of untouched icons when dragging freely (macOS Finder behavior).
            captureUnpinnedPositionsToCustom(cfg);
        }

        const QPoint dropPos = e->position().toPoint();
        if(curIdx.isValid() && !cfg.workArea.isEmpty()) {
            const QRect curVisualRect = listView_->visualRect(curIdx);
            const QPoint curPoint = curVisualRect.topLeft();
            const int curXOffset = (cfg.cellSize.width() - curVisualRect.width()) / 2;
            const QPoint anchorOffset = (cfg.arrangeMode == ArrangeMode::Free && usedGrabOffset)
                                            ? (grabOffset + QPoint(curXOffset, 0))
                                            : QPoint(cfg.cellSize.width() / 2, cfg.cellSize.height() / 2);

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
                QPoint pos = dropPos - anchorOffset;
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
                const QRect vr = listView_->visualRect(idx);
                const int itemXOffset = (cfg.cellSize.width() - vr.width()) / 2;
                QPoint itemDropPos = dropPos - anchorOffset + (vr.topLeft() - curPoint)
                                     + QPoint(curXOffset - itemXOffset, 0);
                if(!cfg.workArea.contains(itemDropPos) && cfg.arrangeMode != ArrangeMode::Free) {
                    itemDropPos = nextPos;
                }
                draggedFiles.erase(file->name());
                reachedLastCell = IconLayoutEngine::placeStickyItem(
                    cfg, file->name(), itemDropPos, customItemPos_, reachedLastCell, pinnedFiles, draggedFiles);
                nextPos = itemDropPos;
                pinnedFiles.insert(file->name());
            }

            if(cfg.arrangeMode == ArrangeMode::Free) {
                // Raise dragged items above all others, keeping relative z-order among peers
                // and putting the primary dragged icon on the very top.
                std::vector<std::string> movedNames;
                movedNames.reserve(static_cast<size_t>(selected.size()) + 1);
                std::string primaryName;
                if(auto primaryFile = proxyModel_->fileInfoFromIndex(curIdx)) {
                    primaryName = primaryFile->name();
                }
                for(const QModelIndex& idx : std::as_const(selected)) {
                    if(auto file = proxyModel_->fileInfoFromIndex(idx); file && file->name() != primaryName) {
                        movedNames.push_back(file->name());
                    }
                }
                std::stable_sort(movedNames.begin(), movedNames.end(), [this](const std::string& a, const std::string& b) {
                    const auto za = itemZOrder_.contains(a) ? itemZOrder_.at(a) : 0;
                    const auto zb = itemZOrder_.contains(b) ? itemZOrder_.at(b) : 0;
                    return za < zb;
                });
                if(!primaryName.empty()) {
                    movedNames.push_back(primaryName);
                }
                IconLayoutEngine::raiseInZOrder(itemZOrder_, movedNames);
                invalidateFreeVisualOrder();

                // Apply updated pixel positions directly and repaint only old+new bounds
                // to avoid queueRelayout()'s full-screen redraw, disk QFile::exists() scan, and flicker.
                QRegion dirty;
                for(const QModelIndex& idx : std::as_const(selected)) {
                    const auto file = proxyModel_->fileInfoFromIndex(idx);
                    if(!file) {
                        continue;
                    }
                    const auto posIt = customItemPos_.find(file->name());
                    if(posIt == customItemPos_.cend()) {
                        continue;
                    }
                    const QRect oldVr = listView_->visualRect(idx);
                    if(!oldVr.isEmpty()) {
                        dirty += oldVr.adjusted(-kDirtyPadPx, -kDirtyPadPx, kDirtyPadPx, kDirtyPadPx);
                    }
                    const QVariant sizeHint = idx.data(Qt::SizeHintRole);
                    const int visualWidth = sizeHint.isValid() ? sizeHint.toSize().width() : cfg.cellSize.width();
                    const int xOffset = (cfg.cellSize.width() - visualWidth) / 2;
                    listView_->setPositionForIndex(posIt->second + QPoint(xOffset, 0), idx);
                    const QRect newVr = listView_->visualRect(idx);
                    if(!newVr.isEmpty()) {
                        dirty += newVr.adjusted(-kDirtyPadPx, -kDirtyPadPx, kDirtyPadPx, kDirtyPadPx);
                    }
                }
                freeDraggedNames_.clear();
                storeCustomPos();
                if(!dirty.isEmpty()) {
                    listView_->viewport()->update(dirty);
                }
                return;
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
                dropFiles(e, std::move(paths), Fm::FilePath::fromUri(vol->rootUri.toUtf8().constData()),
                          FileDropTarget::Volume);
                return;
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
        const auto action = paths.empty() ? Qt::IgnoreAction : fileDropAction(*e, FileDropTarget::Trash);
        respondToDrop(e, action);
        clearDropIndicator();
        if(action == Qt::MoveAction) {
            const Settings& s = static_cast<Application*>(qApp)->settings();
            Fm::FileOperation::trashFiles(paths, s.confirmTrash(), this);
        }
        return;
    }

    // Handle direct drops onto overlapping folders in Free mode using z-ordered hit-testing
    // so QListView::indexAt() cannot misroute the drop to a folder hidden underneath.
    if(isFreePlacementActive() && dropIndex.isValid()) {
        if(auto targetDir = proxyModel_->fileInfoFromIndex(dropIndex); targetDir && targetDir->isDir()) {
            const bool internal = (e->source() == listView_);
            const bool ontoSelected = internal && selectionModel() && selectionModel()->isSelected(dropIndex);
            if(!ontoSelected) {
                if(!targetDir->isWritableDirectory() || !targetDir->isWritable()) {
                    respondToDrop(e, Qt::IgnoreAction);
                    clearDropIndicator();
                    return;
                }
                Fm::FilePathList srcPaths;
                if(internal) {
                    const auto selFiles = selectedFiles();
                    srcPaths.reserve(selFiles.size());
                    for(const auto& item : selFiles) {
                        if(item && item->name() != targetDir->name() && !volumeForFile(item).has_value()) {
                            srcPaths.push_back(item->path());
                        }
                    }
                }
                else if(mimeData->hasUrls()) {
                    const QString targetUri = QString::fromUtf8(targetDir->path().uri().get());
                    const QList<QUrl> urls = mimeData->urls();
                    for(const QUrl& url : urls) {
                        const QString uri = url.toString();
                        if(!uri.isEmpty() && uri != targetUri) {
                            srcPaths.push_back(Fm::FilePath::fromUri(uri.toUtf8().constData()));
                        }
                    }
                }
                if(internal || mimeData->hasUrls()) {
                    dropFiles(e, std::move(srcPaths), targetDir->path(), FileDropTarget::Folder);
                    return;
                }
            }
        }
    }

    // Snapshot positions before delegating external drop; finalized in onDecidingDrop().
    const Settings& settings = app->settings();
    if(!settings.useStacks() && cfg.arrangeMode != ArrangeMode::KeepSorted) {
        storeCustomPos(false);
    }

    pendingExternalDropNames_.clear();
    const bool dropOntoDir = dropIndex.isValid() && proxyModel_ && [&] {
        const auto file = proxyModel_->fileInfoFromIndex(dropIndex);
        return file && file->isDir();
    }();
    if(!dropOntoDir && !crossScreenInternal && mimeData && mimeData->hasUrls()
       && settings.multiScreenPolicy() == MultiScreenPolicy::Independent && !screenName_.isEmpty()) {
        const QString desktopDir = XdgDir::readDesktopDir() + QLatin1Char('/');
        const QList<QUrl> urls = mimeData->urls();
        for(const QUrl& url : urls) {
            const QString name = url.fileName();
            if(!name.isEmpty() && !QFile::exists(desktopDir + name)) {
                pendingExternalDropNames_.append(name);
            }
        }
    }

    Fm::FolderView::childDropEvent(e);

    dropRect_ = QRect();
    listView_->viewport()->update();

    if(dropOntoDir) {
        return;
    }

    if(!settings.useStacks() && cfg.arrangeMode != ArrangeMode::KeepSorted && !cfg.workArea.isEmpty() && mimeData->hasUrls()) {
        const QString desktopDir = XdgDir::readDesktopDir() + QLatin1Char('/');
        QPoint dropPos = e->position().toPoint() - QPoint(cfg.cellSize.width() / 2, cfg.cellSize.height() / 2);
        bool reachedLastCell = false;
        std::set<std::string> pinnedFiles;
        if(trashMonitor_) {
            pinnedFiles.insert("trash-can.desktop");
        }
        const QList<QUrl> urls = mimeData->urls();
        std::vector<std::string> droppedNames;
        for(const QUrl& url : urls) {
            const QString name = url.fileName();
            if(!name.isEmpty() && !QFile::exists(desktopDir + name)) {
                const std::string key = name.toStdString();
                reachedLastCell = IconLayoutEngine::placeStickyItem(
                    cfg, key, dropPos, customItemPos_, reachedLastCell, pinnedFiles);
                pinnedFiles.insert(key);
                droppedNames.push_back(key);
            }
        }
        if(cfg.arrangeMode == ArrangeMode::Free && !droppedNames.empty()) {
            IconLayoutEngine::raiseInZOrder(itemZOrder_, droppedNames);
            invalidateFreeVisualOrder();
        }
    }
}

void DesktopWindow::onDecidingDrop(bool accepted) {
    auto* app = static_cast<Application*>(qApp);
    const Settings& settings = app->settings();
    if(!pendingExternalDropNames_.isEmpty()) {
        const QStringList names = pendingExternalDropNames_;
        pendingExternalDropNames_.clear();
        if(accepted && settings.multiScreenPolicy() == MultiScreenPolicy::Independent && !screenName_.isEmpty()) {
            app->screenAssignments().assignFiles(names, screenName_);
        }
    }
    if(settings.useStacks() || settings.arrangeMode() == ArrangeMode::KeepSorted) {
        return;
    }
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

    if(layoutCfg.arrangeMode == ArrangeMode::Free) {
        const QModelIndex directIdx = freeModeIndexAt(pos);
        if(directIdx.isValid() && directIdx.model()) {
            const QVariant data = directIdx.model()->data(directIdx, Fm::FolderModel::Role::FileInfoRole);
            const auto info = data.value<std::shared_ptr<const Fm::FileInfo>>();
            if(isTrash && isTrashCan(info)) {
                *isTrash = true;
            }
        }
        return directIdx;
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
    cancelSpringLoad();
    saveItemPositions();
    DesktopView::closeEvent(event);
}

void DesktopWindow::hideEvent(QHideEvent* event) {
    cancelSpringLoad();
    hasPaintedFrame_ = false;
    hasAppliedInputRegion_ = false;
    inputRegionCommitPending_ = false;
    DesktopView::hideEvent(event);
}

void DesktopWindow::paintEvent(QPaintEvent* event) {
    if(!hasPaintedFrame_) {
        hasPaintedFrame_ = true;
        if((!inputHoleRects_.isEmpty() && !hasAppliedInputRegion_)
           || (inputHoleRects_.isEmpty() && hasAppliedInputRegion_)) {
            syncInputRegion(false, false);
        }
    }
    // Qt's backingstore flush commits this frame right after paintEvent returns.
    inputRegionCommitPending_ = false;

    // Clear the backing store with full alpha transparency so the underlying
    // Noctalia wallpaper surface passes straight through without leaving drag trails.
    QPainter painter(this);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(event->rect(), Qt::transparent);
}

void DesktopWindow::showEvent(QShowEvent* event) {
    DesktopView::showEvent(event);
    DesktopSurface::disableBlurBehind(this);
    refreshNoctaliaWidgets(false);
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
