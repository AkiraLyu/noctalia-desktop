/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_SETTINGS_H
#define NOCTALIA_DESKTOP_SETTINGS_H

#include "layoutengine.h"
#include "phase5core.h"
#include "stackmodel.h"
#include "thememanager.h"
#include "volumesource.h"

#include <QColor>
#include <QFont>
#include <QHash>
#include <QMargins>
#include <QObject>
#include <QSize>
#include <QString>
#include <QStringList>

#include <libfm-qt6/core/archiver.h>
#include <libfm-qt6/core/legacy/fm-config.h>
#include <libfm-qt6/core/thumbnailjob.h>
#include <libfm-qt6/foldermodel.h>

namespace NoctaliaDesktop {

enum class SurfaceLayer {
    Bottom,
    Background
};

enum class KeyboardFocusMode {
    OnDemand,
    None
};

class Settings : public QObject {
    Q_OBJECT
public:
    Settings();
    ~Settings() override;

    bool load(QString profile = QStringLiteral("default"));
    bool save(QString profile = QString());

    bool loadFile(const QString& filePath);
    bool saveFile(const QString& filePath) const;

    static QString xdgUserConfigDir();
    static QString profileDir(const QString& profile, bool useFallback = false);

    QString profileName() const { return profileName_; }

    // [System]
    bool supportTrash() const { return supportTrash_; }

    QString fallbackIconThemeName() const { return fallbackIconThemeName_; }
    void setFallbackIconThemeName(const QString& name) { fallbackIconThemeName_ = name; }

    bool useFallbackIconTheme() const { return useFallbackIconTheme_; }

    QString fileManager() const { return fileManager_; }
    void setFileManager(const QString& command) { fileManager_ = command.trimmed(); }

    QString terminal() const { return terminal_; }
    void setTerminal(const QString& terminalCommand);

    QString archiver() const { return archiver_; }
    void setArchiver(const QString& archiver) {
        archiver_ = archiver;
        if(!archiver_.isEmpty()) {
            Fm::Archiver::setDefaultArchiverByName(archiver_.toLocal8Bit().constData());
        }
    }

    QString quickLookCommand() const { return quickLookCommand_; }
    void setQuickLookCommand(const QString& command) { quickLookCommand_ = command.trimmed(); }

    bool siUnit() const { return siUnit_; }
    void setSiUnit(bool value) {
        siUnit_ = value;
        fm_config->si_unit = static_cast<gboolean>(siUnit_);
    }

    bool onlyUserTemplates() const { return onlyUserTemplates_; }
    void setOnlyUserTemplates(bool value) {
        onlyUserTemplates_ = value;
        fm_config->only_user_templates = onlyUserTemplates_;
    }

    bool templateTypeOnce() const { return templateTypeOnce_; }
    void setTemplateTypeOnce(bool value) {
        templateTypeOnce_ = value;
        fm_config->template_type_once = templateTypeOnce_;
    }

    bool templateRunApp() const { return templateRunApp_; }
    void setTemplateRunApp(bool value) {
        templateRunApp_ = value;
        fm_config->template_run_app = templateRunApp_;
    }

    // [Behavior]
    bool useTrash() const { return supportTrash_ ? useTrash_ : false; }
    void setUseTrash(bool value) { useTrash_ = value; }

    bool singleClick() const { return singleClick_; }
    void setSingleClick(bool value) { singleClick_ = value; }

    int autoSelectionDelay() const { return autoSelectionDelay_; }
    void setAutoSelectionDelay(int delayMs) { autoSelectionDelay_ = delayMs; }

    bool ctrlRightClick() const { return ctrlRightClick_; }
    void setCtrlRightClick(bool value) { ctrlRightClick_ = value; }

    bool confirmDelete() const { return confirmDelete_; }
    void setConfirmDelete(bool value) { confirmDelete_ = value; }

    bool noUsbTrash() const { return noUsbTrash_; }
    void setNoUsbTrash(bool value) {
        noUsbTrash_ = value;
        fm_config->no_usb_trash = noUsbTrash_;
    }

    bool confirmTrash() const { return confirmTrash_; }
    void setConfirmTrash(bool value) { confirmTrash_ = value; }

    bool quickExec() const { return quickExec_; }
    void setQuickExec(bool value) {
        quickExec_ = value;
        fm_config->quick_exec = quickExec_;
    }

    bool selectNewFiles() const { return selectNewFiles_; }
    void setSelectNewFiles(bool value) { selectNewFiles_ = value; }

    bool returnKeyRenames() const { return returnKeyRenames_; }
    void setReturnKeyRenames(bool value) { returnKeyRenames_ = value; }

    bool clickLabelToRename() const { return clickLabelToRename_; }
    void setClickLabelToRename(bool value) { clickLabelToRename_ = value; }

    bool springLoadedFolders() const { return springLoadedFolders_; }
    void setSpringLoadedFolders(bool enabled) { springLoadedFolders_ = enabled; }

    bool springLoadedNewWindow() const { return springLoadedNewWindow_; }
    void setSpringLoadedNewWindow(bool enabled) { springLoadedNewWindow_ = enabled; }

    int springLoadedDelayMs() const { return springLoadedDelayMs_; }
    void setSpringLoadedDelayMs(int delayMs);

    // [Desktop]
    QFont desktopFont() const { return desktopFont_; }
    void setDesktopFont(const QFont& font) { desktopFont_ = font; }

    QColor desktopFgColor() const { return desktopFgColor_; }
    void setDesktopFgColor(const QColor& color) { desktopFgColor_ = color; }

    QColor desktopShadowColor() const { return desktopShadowColor_; }
    void setDesktopShadowColor(const QColor& color) { desktopShadowColor_ = color; }

    QColor desktopAccentColor() const { return desktopAccentColor_; }
    void setDesktopAccentColor(const QColor& color) { desktopAccentColor_ = color; }

    bool followNoctaliaTheme() const { return followNoctaliaTheme_; }
    void setFollowNoctaliaTheme(bool follow) { followNoctaliaTheme_ = follow; }

    QString themePalettePath() const { return themePalettePath_; }
    void setThemePalettePath(const QString& path) { themePalettePath_ = path.trimmed(); }

    int maxLabelLines() const { return maxLabelLines_; }
    void setMaxLabelLines(int lines);

    LabelBackdropStyle labelBackdropStyle() const { return labelBackdropStyle_; }
    void setLabelBackdropStyle(LabelBackdropStyle style) { labelBackdropStyle_ = style; }

    int labelHaloRadius() const { return labelHaloRadius_; }
    void setLabelHaloRadius(int radiusPx);

    int labelHaloStrength() const { return labelHaloStrength_; }
    void setLabelHaloStrength(int strengthPercent);

    bool showUntrustedBadge() const { return showUntrustedBadge_; }
    void setShowUntrustedBadge(bool show) { showUntrustedBadge_ = show; }

    bool showSymlinkBadge() const { return showSymlinkBadge_; }
    void setShowSymlinkBadge(bool show) { showSymlinkBadge_ = show; }

    bool showTagDots() const { return showTagDots_; }
    void setShowTagDots(bool show) { showTagDots_ = show; }

    MultiScreenPolicy multiScreenPolicy() const { return multiScreenPolicy_; }
    void setMultiScreenPolicy(MultiScreenPolicy policy) { multiScreenPolicy_ = policy; }

    int desktopIconSize() const { return desktopIconSize_; }
    void setDesktopIconSize(int size);

    QStringList desktopShortcuts() const { return desktopShortcuts_; }
    void setDesktopShortcuts(const QStringList& shortcuts) { desktopShortcuts_ = shortcuts; }

    bool desktopShowHidden() const { return desktopShowHidden_; }
    void setDesktopShowHidden(bool show) { desktopShowHidden_ = show; }

    bool desktopHideItems(const QString& screenName = QString()) const;
    void setDesktopHideItems(bool hide, const QString& screenName = QString());

    Qt::SortOrder desktopSortOrder() const { return desktopSortOrder_; }
    void setDesktopSortOrder(Qt::SortOrder order) { desktopSortOrder_ = order; }

    Fm::FolderModel::ColumnId desktopSortColumn() const { return desktopSortColumn_; }
    void setDesktopSortColumn(Fm::FolderModel::ColumnId column) { desktopSortColumn_ = column; }

    bool desktopSortFolderFirst() const { return desktopSortFolderFirst_; }
    void setDesktopSortFolderFirst(bool folderFirst) { desktopSortFolderFirst_ = folderFirst; }

    bool desktopSortHiddenLast() const { return desktopSortHiddenLast_; }
    void setDesktopSortHiddenLast(bool hiddenLast) { desktopSortHiddenLast_ = hiddenLast; }

    bool desktopNoTooltip() const { return desktopNoTooltip_; }
    void setDesktopNoTooltip(bool noTooltip) { desktopNoTooltip_ = noTooltip; }

    QSize desktopCellMargins() const { return desktopCellMargins_; }
    void setDesktopCellMargins(const QSize& margins);

    QMargins workAreaMargins() const { return workAreaMargins_; }
    void setWorkAreaMargins(const QMargins& margins);

    bool shadowHidden() const { return shadowHidden_; }
    void setShadowHidden(bool value) { shadowHidden_ = value; }

    bool backupAsHidden() const { return backupAsHidden_; }
    void setBackupAsHidden(bool value) {
        backupAsHidden_ = value;
        fm_config->backup_as_hidden = backupAsHidden_;
    }

    bool allSticky() const { return allSticky_; }
    void setAllSticky(bool sticky) { allSticky_ = sticky; }

    bool showNoctaliaMenuActions() const { return showNoctaliaMenuActions_; }
    void setShowNoctaliaMenuActions(bool show) { showNoctaliaMenuActions_ = show; }

    // [Layout]
    LayoutAnchor layoutAnchor() const { return layoutAnchor_; }
    void setLayoutAnchor(LayoutAnchor anchor) { layoutAnchor_ = anchor; }

    ArrangeMode arrangeMode() const { return arrangeMode_; }
    void setArrangeMode(ArrangeMode mode) { arrangeMode_ = mode; }

    bool useStacks() const { return useStacks_; }
    void setUseStacks(bool use) { useStacks_ = use; }

    StackGroupBy stackGroupBy() const { return stackGroupBy_; }
    void setStackGroupBy(StackGroupBy mode) { stackGroupBy_ = mode; }

    // [Wayland]
    SurfaceLayer surfaceLayer() const { return surfaceLayer_; }
    void setSurfaceLayer(SurfaceLayer layer) { surfaceLayer_ = layer; }

    QString layerNamespace() const { return layerNamespace_; }
    void setLayerNamespace(const QString& ns);

    bool respectExclusiveZones() const { return respectExclusiveZones_; }
    void setRespectExclusiveZones(bool respect) { respectExclusiveZones_ = respect; }

    KeyboardFocusMode keyboardFocusMode() const { return keyboardFocusMode_; }
    void setKeyboardFocusMode(KeyboardFocusMode mode) { keyboardFocusMode_ = mode; }

    bool avoidNoctaliaWidgets() const { return avoidNoctaliaWidgets_; }
    void setAvoidNoctaliaWidgets(bool avoid) { avoidNoctaliaWidgets_ = avoid; }

    bool passthroughWidgetInput() const { return passthroughWidgetInput_; }
    void setPassthroughWidgetInput(bool passthrough) { passthroughWidgetInput_ = passthrough; }

    int widgetAvoidancePadding() const { return widgetAvoidancePadding_; }
    void setWidgetAvoidancePadding(int paddingPx);

    // [Volumes]
    bool showHardDisks() const { return showHardDisks_; }
    void setShowHardDisks(bool show) { showHardDisks_ = show; }

    bool showExternalDisks() const { return showExternalDisks_; }
    void setShowExternalDisks(bool show) { showExternalDisks_ = show; }

    bool showRemovableMedia() const { return showRemovableMedia_; }
    void setShowRemovableMedia(bool show) { showRemovableMedia_ = show; }

    bool showConnectedServers() const { return showConnectedServers_; }
    void setShowConnectedServers(bool show) { showConnectedServers_ = show; }

    bool volumesFirst() const { return volumesFirst_; }
    void setVolumesFirst(bool first) { volumesFirst_ = first; }

    VolumeFilter volumeFilter() const;

    // [Thumbnail]
    bool showThumbnails() const { return showThumbnails_; }
    void setShowThumbnails(bool show) { showThumbnails_ = show; }

    bool thumbnailLocalFilesOnly() const { return Fm::ThumbnailJob::localFilesOnly(); }
    void setThumbnailLocalFilesOnly(bool value) { Fm::ThumbnailJob::setLocalFilesOnly(value); }

    int maxThumbnailFileSize() const { return Fm::ThumbnailJob::maxThumbnailFileSize(); }
    void setMaxThumbnailFileSize(int size) { Fm::ThumbnailJob::setMaxThumbnailFileSize(size); }

    int maxExternalThumbnailFileSize() const { return Fm::ThumbnailJob::maxExternalThumbnailFileSize(); }
    void setMaxExternalThumbnailFileSize(int size) { Fm::ThumbnailJob::setMaxExternalThumbnailFileSize(size); }

    // [Shortcuts]
    const QHash<QString, QString>& customShortcuts() const { return customShortcuts_; }
    void setCustomShortcut(const QString& action, const QString& portableKey);

    // String conversion helpers
    static QString layoutAnchorToString(LayoutAnchor anchor);
    static LayoutAnchor layoutAnchorFromString(const QString& str);

    static QString arrangeModeToString(ArrangeMode mode);
    static ArrangeMode arrangeModeFromString(const QString& str);

    static QString surfaceLayerToString(SurfaceLayer layer);
    static SurfaceLayer surfaceLayerFromString(const QString& str);

    static QString keyboardFocusModeToString(KeyboardFocusMode mode);
    static KeyboardFocusMode keyboardFocusModeFromString(const QString& str);

private:
    QString profileName_;
    bool supportTrash_;

    // [System]
    QString fallbackIconThemeName_;
    bool useFallbackIconTheme_;
    QString fileManager_;
    QString terminal_;
    QString archiver_;
    QString quickLookCommand_;
    bool siUnit_;
    bool onlyUserTemplates_;
    bool templateTypeOnce_;
    bool templateRunApp_;

    // [Behavior]
    bool useTrash_;
    bool singleClick_;
    int autoSelectionDelay_;
    bool ctrlRightClick_;
    bool confirmDelete_;
    bool noUsbTrash_;
    bool confirmTrash_;
    bool quickExec_;
    bool selectNewFiles_;
    bool returnKeyRenames_;
    bool clickLabelToRename_;
    bool springLoadedFolders_;
    bool springLoadedNewWindow_;
    int springLoadedDelayMs_;

    // [Desktop]
    QStringList screenNames_;
    QFont desktopFont_;
    QColor desktopFgColor_;
    QColor desktopShadowColor_;
    QColor desktopAccentColor_;
    bool followNoctaliaTheme_;
    QString themePalettePath_;
    int maxLabelLines_;
    LabelBackdropStyle labelBackdropStyle_;
    int labelHaloRadius_;
    int labelHaloStrength_;
    bool showUntrustedBadge_;
    bool showSymlinkBadge_;
    bool showTagDots_;
    MultiScreenPolicy multiScreenPolicy_;
    int desktopIconSize_;
    QStringList desktopShortcuts_;
    bool desktopShowHidden_;
    bool desktopHideItems_;
    QHash<QString, bool> desktopHideItemsOnScreens_;
    Qt::SortOrder desktopSortOrder_;
    Fm::FolderModel::ColumnId desktopSortColumn_;
    bool desktopSortFolderFirst_;
    bool desktopSortHiddenLast_;
    bool desktopNoTooltip_;
    QSize desktopCellMargins_;
    QMargins workAreaMargins_;
    bool shadowHidden_;
    bool backupAsHidden_;
    bool allSticky_;
    bool showNoctaliaMenuActions_;

    // [Layout]
    LayoutAnchor layoutAnchor_;
    ArrangeMode arrangeMode_;
    bool useStacks_;
    StackGroupBy stackGroupBy_;

    // [Wayland]
    SurfaceLayer surfaceLayer_;
    QString layerNamespace_;
    bool respectExclusiveZones_;
    KeyboardFocusMode keyboardFocusMode_;
    bool avoidNoctaliaWidgets_;
    bool passthroughWidgetInput_;
    int widgetAvoidancePadding_;

    // [Volumes]
    bool showHardDisks_;
    bool showExternalDisks_;
    bool showRemovableMedia_;
    bool showConnectedServers_;
    bool volumesFirst_;

    // [Thumbnail]
    bool showThumbnails_;

    // [Shortcuts]
    QHash<QString, QString> customShortcuts_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_SETTINGS_H
