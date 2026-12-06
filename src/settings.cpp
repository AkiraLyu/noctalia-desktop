/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "settings.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>
#include <unistd.h>

#include <libfm-qt6/core/terminal.h>
#include <libfm-qt6/utilities.h>

namespace NoctaliaDesktop {

namespace {

const char* sortOrderToString(Qt::SortOrder order) {
    return (order == Qt::DescendingOrder) ? "descending" : "ascending";
}

Qt::SortOrder sortOrderFromString(const QString& str) {
    return (str.compare(QLatin1String("descending"), Qt::CaseInsensitive) == 0)
               ? Qt::DescendingOrder
               : Qt::AscendingOrder;
}

const char* sortColumnToString(Fm::FolderModel::ColumnId value) {
    switch(value) {
    case Fm::FolderModel::ColumnFileType:
        return "type";
    case Fm::FolderModel::ColumnFileSize:
        return "size";
    case Fm::FolderModel::ColumnFileMTime:
        return "mtime";
    case Fm::FolderModel::ColumnFileCrTime:
        return "crtime";
    case Fm::FolderModel::ColumnFileDTime:
        return "dtime";
    case Fm::FolderModel::ColumnFileOwner:
        return "owner";
    case Fm::FolderModel::ColumnFileGroup:
        return "group";
    case Fm::FolderModel::ColumnFileName:
    default:
        return "name";
    }
}

Fm::FolderModel::ColumnId sortColumnFromString(const QString& str) {
    const QString lowered = str.trimmed().toLower();
    if(lowered == QLatin1String("type")) {
        return Fm::FolderModel::ColumnFileType;
    }
    if(lowered == QLatin1String("size")) {
        return Fm::FolderModel::ColumnFileSize;
    }
    if(lowered == QLatin1String("mtime")) {
        return Fm::FolderModel::ColumnFileMTime;
    }
    if(lowered == QLatin1String("crtime")) {
        return Fm::FolderModel::ColumnFileCrTime;
    }
    if(lowered == QLatin1String("dtime")) {
        return Fm::FolderModel::ColumnFileDTime;
    }
    if(lowered == QLatin1String("owner")) {
        return Fm::FolderModel::ColumnFileOwner;
    }
    if(lowered == QLatin1String("group")) {
        return Fm::FolderModel::ColumnFileGroup;
    }
    return Fm::FolderModel::ColumnFileName;
}

QColor parseColorOrDefault(const QString& value, const QColor& fallback) {
    const QColor parsed = QColor::fromString(value);
    return parsed.isValid() ? parsed : fallback;
}

} // namespace

Settings::Settings()
    : QObject(),
      profileName_(QStringLiteral("default")),
      supportTrash_(Fm::uriExists("trash:///")),
      fallbackIconThemeName_(QStringLiteral("breeze")),
      useFallbackIconTheme_(QIcon::themeName().isEmpty() || QIcon::themeName() == QLatin1String("hicolor")),
      fileManager_(),
      terminal_(),
      archiver_(),
      quickLookCommand_(),
      siUnit_(false),
      onlyUserTemplates_(false),
      templateTypeOnce_(false),
      templateRunApp_(false),
      useTrash_(true),
      singleClick_(false),
      autoSelectionDelay_(600),
      ctrlRightClick_(false),
      confirmDelete_(true),
      noUsbTrash_(false),
      confirmTrash_(false),
      quickExec_(false),
      selectNewFiles_(false),
      returnKeyRenames_(true),
      clickLabelToRename_(true),
      springLoadedFolders_(true),
      springLoadedNewWindow_(true),
      springLoadedDelayMs_(800),
      screenNames_(),
      desktopFont_(),
      desktopFgColor_(Qt::white),
      desktopShadowColor_(QColor(0, 0, 0, 195)),
      desktopAccentColor_(),
      followNoctaliaTheme_(true),
      themePalettePath_(),
      maxLabelLines_(2),
      labelBackdropStyle_(LabelBackdropStyle::ScrimPill),
      labelHaloRadius_(4),
      labelHaloStrength_(100),
      showUntrustedBadge_(false),
      showSymlinkBadge_(true),
      showTagDots_(true),
      multiScreenPolicy_(MultiScreenPolicy::Independent),
      desktopIconSize_(64),
      desktopShortcuts_(),
      desktopShowHidden_(false),
      desktopHideItems_(false),
      desktopHideItemsOnScreens_(),
      desktopSortOrder_(Qt::AscendingOrder),
      desktopSortColumn_(Fm::FolderModel::ColumnFileName),
      desktopSortFolderFirst_(true),
      desktopSortHiddenLast_(false),
      desktopNoTooltip_(false),
      desktopCellMargins_(QSize(6, 4)),
      workAreaMargins_(QMargins(16, 16, 16, 16)),
      shadowHidden_(true),
      backupAsHidden_(false),
      allSticky_(false),
      showNoctaliaMenuActions_(true),
      layoutAnchor_(LayoutAnchor::TopRight),
      arrangeMode_(ArrangeMode::SnapToGrid),
      useStacks_(false),
      stackGroupBy_(StackGroupBy::Kind),
      surfaceLayer_(SurfaceLayer::Bottom),
      layerNamespace_(QStringLiteral("noctalia-desktop")),
      respectExclusiveZones_(true),
      keyboardFocusMode_(KeyboardFocusMode::OnDemand),
      avoidNoctaliaWidgets_(true),
      passthroughWidgetInput_(true),
      widgetAvoidancePadding_(8),
      showHardDisks_(false),
      showExternalDisks_(true),
      showRemovableMedia_(true),
      showConnectedServers_(true),
      volumesFirst_(true),
      showThumbnails_(true),
      customShortcuts_() {
}

Settings::~Settings() = default;

QString Settings::xdgUserConfigDir() {
    QString dirName;
    if(::geteuid() != 0) {
        dirName = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    }
    if(dirName.isEmpty()) {
        dirName = QDir::homePath() + QLatin1String("/.config");
    }
    return dirName;
}

QString Settings::profileDir(const QString& profile, bool useFallback) {
    const QString effectiveProfile = profile.isEmpty() ? QStringLiteral("default") : profile;
    QString dirName = xdgUserConfigDir() + QStringLiteral("/noctalia-desktop/") + effectiveProfile;

    if(useFallback && !QFile::exists(dirName + QStringLiteral("/settings.conf"))) {
        const QStringList confList = QStandardPaths::standardLocations(QStandardPaths::ConfigLocation);
        for(const QString& confRoot : confList) {
            const QString candidate = confRoot + QStringLiteral("/noctalia-desktop/") + effectiveProfile;
            if(candidate != dirName && QFile::exists(candidate + QStringLiteral("/settings.conf"))) {
                return candidate;
            }
        }
#ifdef NOCTALIA_DESKTOP_DATA_DIR
        const QString dataCandidate = QStringLiteral(NOCTALIA_DESKTOP_DATA_DIR) + QLatin1Char('/') + effectiveProfile;
        if(QFile::exists(dataCandidate + QStringLiteral("/settings.conf"))) {
            return dataCandidate;
        }
#endif
    }
    return dirName;
}

bool Settings::load(QString profile) {
    profileName_ = profile.isEmpty() ? QStringLiteral("default") : profile;
    const QString fileName = profileDir(profileName_, true) + QStringLiteral("/settings.conf");
    return loadFile(fileName);
}

bool Settings::save(QString profile) {
    const QString targetProfile = profile.isEmpty() ? profileName_ : profile;
    const QString dir = profileDir(targetProfile, false);
    QDir().mkpath(dir);
    return saveFile(dir + QStringLiteral("/settings.conf"));
}

bool Settings::loadFile(const QString& filePath) {
    QSettings s(filePath, QSettings::IniFormat);

    s.beginGroup(QStringLiteral("System"));
    fallbackIconThemeName_ = s.value(QStringLiteral("FallbackIconThemeName"), QStringLiteral("breeze")).toString();
    if(fallbackIconThemeName_.isEmpty()) {
        fallbackIconThemeName_ = QStringLiteral("breeze");
    }
    setFileManager(s.value(QStringLiteral("FileManager")).toString());
    setTerminal(s.value(QStringLiteral("Terminal")).toString());
    setArchiver(s.value(QStringLiteral("Archiver")).toString());
    setQuickLookCommand(s.value(QStringLiteral("QuickLookCommand")).toString());
    setSiUnit(s.value(QStringLiteral("SIUnit"), false).toBool());
    setOnlyUserTemplates(s.value(QStringLiteral("OnlyUserTemplates"), false).toBool());
    setTemplateTypeOnce(s.value(QStringLiteral("TemplateTypeOnce"), false).toBool());
    setTemplateRunApp(s.value(QStringLiteral("TemplateRunApp"), false).toBool());
    s.endGroup();

    s.beginGroup(QStringLiteral("Behavior"));
    useTrash_ = s.value(QStringLiteral("UseTrash"), true).toBool();
    singleClick_ = s.value(QStringLiteral("SingleClick"), false).toBool();
    autoSelectionDelay_ = std::clamp(s.value(QStringLiteral("AutoSelectionDelay"), 600).toInt(), 0, 5000);
    ctrlRightClick_ = s.value(QStringLiteral("CtrlRightClick"), false).toBool();
    confirmDelete_ = s.value(QStringLiteral("ConfirmDelete"), true).toBool();
    setNoUsbTrash(s.value(QStringLiteral("NoUsbTrash"), false).toBool());
    confirmTrash_ = s.value(QStringLiteral("ConfirmTrash"), false).toBool();
    setQuickExec(s.value(QStringLiteral("QuickExec"), false).toBool());
    selectNewFiles_ = s.value(QStringLiteral("SelectNewFiles"), false).toBool();
    returnKeyRenames_ = s.value(QStringLiteral("ReturnKeyRenames"), true).toBool();
    clickLabelToRename_ = s.value(QStringLiteral("ClickLabelToRename"), true).toBool();
    springLoadedFolders_ = s.value(QStringLiteral("SpringLoadedFolders"), true).toBool();
    springLoadedNewWindow_ = s.value(QStringLiteral("SpringLoadedNewWindow"), true).toBool();
    setSpringLoadedDelayMs(s.value(QStringLiteral("SpringLoadedDelayMs"), 800).toInt());
    s.endGroup();

    s.beginGroup(QStringLiteral("Desktop"));
    screenNames_ = s.value(QStringLiteral("ScreenNames")).toStringList();
    screenNames_.removeAll(QString());
    screenNames_.removeDuplicates();
    desktopFgColor_ = parseColorOrDefault(
        s.value(QStringLiteral("FgColor"), QStringLiteral("#ffffff")).toString(), Qt::white);
    desktopShadowColor_ = parseColorOrDefault(
        s.value(QStringLiteral("ShadowColor"), QStringLiteral("#c3000000")).toString(), QColor(0, 0, 0, 195));
    const QString accentStr = s.value(QStringLiteral("AccentColor")).toString().trimmed();
    desktopAccentColor_ = accentStr.isEmpty() ? QColor() : QColor::fromString(accentStr);
    followNoctaliaTheme_ = s.value(QStringLiteral("FollowNoctaliaTheme"), true).toBool();
    setThemePalettePath(s.value(QStringLiteral("ThemePalettePath")).toString());
    setMaxLabelLines(s.value(QStringLiteral("MaxLabelLines"), 2).toInt());
    labelBackdropStyle_ = ThemePaletteParser::labelBackdropFromString(
        s.value(QStringLiteral("LabelBackdrop"), QStringLiteral("scrim")).toString());
    setLabelHaloRadius(s.value(QStringLiteral("LabelHaloRadius"), 4).toInt());
    setLabelHaloStrength(s.value(QStringLiteral("LabelHaloStrength"), 100).toInt());
    showUntrustedBadge_ = s.value(QStringLiteral("ShowUntrustedBadge"), false).toBool();
    showSymlinkBadge_ = s.value(QStringLiteral("ShowSymlinkBadge"), true).toBool();
    showTagDots_ = s.value(QStringLiteral("ShowTagDots"), true).toBool();
    multiScreenPolicy_ = ScreenAssignmentResolver::policyFromString(
        s.value(QStringLiteral("MultiScreenMode"), QStringLiteral("independent")).toString());
    if(s.contains(QStringLiteral("Font"))) {
        desktopFont_.fromString(s.value(QStringLiteral("Font")).toString());
    }
    else {
        desktopFont_ = QApplication::font();
    }
    setDesktopIconSize(s.value(QStringLiteral("DesktopIconSize"), 64).toInt());
    desktopShortcuts_ = s.value(QStringLiteral("DesktopShortcuts")).toStringList();
    desktopShortcuts_.removeAll(QString());
    desktopShowHidden_ = s.value(QStringLiteral("ShowHidden"), false).toBool();

    desktopHideItems_ = s.value(QStringLiteral("HideItems"), false).toBool();
    desktopHideItemsOnScreens_.clear();
    for(const QString& screenName : std::as_const(screenNames_)) {
        desktopHideItemsOnScreens_.insert(
            screenName, s.value(QStringLiteral("HideItems-%1").arg(screenName), false).toBool());
    }

    desktopSortOrder_ = sortOrderFromString(s.value(QStringLiteral("SortOrder"), QStringLiteral("ascending")).toString());
    desktopSortColumn_ = sortColumnFromString(s.value(QStringLiteral("SortColumn"), QStringLiteral("name")).toString());
    desktopSortFolderFirst_ = s.value(QStringLiteral("SortFolderFirst"), true).toBool();
    desktopSortHiddenLast_ = s.value(QStringLiteral("SortHiddenLast"), false).toBool();
    desktopNoTooltip_ = s.value(QStringLiteral("NoItemTooltip"), false).toBool();
    setDesktopCellMargins(s.value(QStringLiteral("DesktopCellMargins"), QSize(6, 4)).toSize());

    const QVariantList marginList = s.value(QStringLiteral("WorkAreaMargins")).toList();
    if(marginList.size() >= 4) {
        setWorkAreaMargins(QMargins(
            marginList.at(0).toInt(),
            marginList.at(1).toInt(),
            marginList.at(2).toInt(),
            marginList.at(3).toInt()));
    }

    shadowHidden_ = s.value(QStringLiteral("ShadowHidden"), true).toBool();
    setBackupAsHidden(s.value(QStringLiteral("BackupAsHidden"), false).toBool());
    allSticky_ = s.value(QStringLiteral("AllSticky"), false).toBool();
    showNoctaliaMenuActions_ = s.value(QStringLiteral("ShowNoctaliaMenuActions"), true).toBool();
    s.endGroup();

    s.beginGroup(QStringLiteral("Layout"));
    layoutAnchor_ = layoutAnchorFromString(s.value(QStringLiteral("Anchor"), QStringLiteral("top-right")).toString());
    arrangeMode_ = arrangeModeFromString(s.value(QStringLiteral("ArrangeMode"), QStringLiteral("snap-to-grid")).toString());
    useStacks_ = s.value(QStringLiteral("UseStacks"), false).toBool();
    stackGroupBy_ = StackClassifier::stackGroupByFromString(
        s.value(QStringLiteral("StackGroupBy"), QStringLiteral("kind")).toString());
    s.endGroup();

    s.beginGroup(QStringLiteral("Wayland"));
    surfaceLayer_ = surfaceLayerFromString(s.value(QStringLiteral("Layer"), QStringLiteral("bottom")).toString());
    setLayerNamespace(s.value(QStringLiteral("Namespace"), QStringLiteral("noctalia-desktop")).toString());
    respectExclusiveZones_ = s.value(QStringLiteral("RespectExclusiveZones"), true).toBool();
    keyboardFocusMode_ = keyboardFocusModeFromString(
        s.value(QStringLiteral("KeyboardInteractivity"), QStringLiteral("on-demand")).toString());
    avoidNoctaliaWidgets_ = s.value(QStringLiteral("AvoidNoctaliaWidgets"), true).toBool();
    passthroughWidgetInput_ = s.value(QStringLiteral("PassthroughWidgetInput"), true).toBool();
    setWidgetAvoidancePadding(s.value(QStringLiteral("WidgetAvoidancePadding"), 8).toInt());
    s.endGroup();

    s.beginGroup(QStringLiteral("Volumes"));
    showHardDisks_ = s.value(QStringLiteral("ShowHardDisks"), false).toBool();
    showExternalDisks_ = s.value(QStringLiteral("ShowExternalDisks"), true).toBool();
    showRemovableMedia_ = s.value(QStringLiteral("ShowRemovableMedia"), true).toBool();
    showConnectedServers_ = s.value(QStringLiteral("ShowConnectedServers"), true).toBool();
    volumesFirst_ = s.value(QStringLiteral("VolumesFirst"), true).toBool();
    s.endGroup();

    s.beginGroup(QStringLiteral("Thumbnail"));
    showThumbnails_ = s.value(QStringLiteral("ShowThumbnails"), true).toBool();
    setMaxThumbnailFileSize(s.value(QStringLiteral("MaxThumbnailFileSize"), 4096).toInt());
    setMaxExternalThumbnailFileSize(s.value(QStringLiteral("MaxExternalThumbnailFileSize"), -1).toInt());
    setThumbnailLocalFilesOnly(s.value(QStringLiteral("ThumbnailLocalFilesOnly"), true).toBool());
    s.endGroup();

    customShortcuts_.clear();
    s.beginGroup(QStringLiteral("Shortcuts"));
    const QStringList keys = s.childKeys();
    for(const QString& key : keys) {
        customShortcuts_.insert(key, s.value(key).toString());
    }
    s.endGroup();

    return true;
}

bool Settings::saveFile(const QString& filePath) const {
    QSettings s(filePath, QSettings::IniFormat);

    s.beginGroup(QStringLiteral("System"));
    s.setValue(QStringLiteral("FallbackIconThemeName"), fallbackIconThemeName_);
    s.setValue(QStringLiteral("FileManager"), fileManager_);
    s.setValue(QStringLiteral("Terminal"), terminal_);
    s.setValue(QStringLiteral("Archiver"), archiver_);
    s.setValue(QStringLiteral("QuickLookCommand"), quickLookCommand_);
    s.setValue(QStringLiteral("SIUnit"), siUnit_);
    s.setValue(QStringLiteral("OnlyUserTemplates"), onlyUserTemplates_);
    s.setValue(QStringLiteral("TemplateTypeOnce"), templateTypeOnce_);
    s.setValue(QStringLiteral("TemplateRunApp"), templateRunApp_);
    s.endGroup();

    s.beginGroup(QStringLiteral("Behavior"));
    s.setValue(QStringLiteral("UseTrash"), useTrash_);
    s.setValue(QStringLiteral("SingleClick"), singleClick_);
    s.setValue(QStringLiteral("AutoSelectionDelay"), autoSelectionDelay_);
    s.setValue(QStringLiteral("CtrlRightClick"), ctrlRightClick_);
    s.setValue(QStringLiteral("ConfirmDelete"), confirmDelete_);
    s.setValue(QStringLiteral("NoUsbTrash"), noUsbTrash_);
    s.setValue(QStringLiteral("ConfirmTrash"), confirmTrash_);
    s.setValue(QStringLiteral("QuickExec"), quickExec_);
    s.setValue(QStringLiteral("SelectNewFiles"), selectNewFiles_);
    s.setValue(QStringLiteral("ReturnKeyRenames"), returnKeyRenames_);
    s.setValue(QStringLiteral("ClickLabelToRename"), clickLabelToRename_);
    s.setValue(QStringLiteral("SpringLoadedFolders"), springLoadedFolders_);
    s.setValue(QStringLiteral("SpringLoadedNewWindow"), springLoadedNewWindow_);
    s.setValue(QStringLiteral("SpringLoadedDelayMs"), springLoadedDelayMs_);
    s.endGroup();

    s.beginGroup(QStringLiteral("Desktop"));
    s.setValue(QStringLiteral("ScreenNames"), screenNames_);
    s.setValue(QStringLiteral("FgColor"), desktopFgColor_.name(QColor::HexArgb));
    s.setValue(QStringLiteral("ShadowColor"), desktopShadowColor_.name(QColor::HexArgb));
    s.setValue(
        QStringLiteral("AccentColor"),
        desktopAccentColor_.isValid() ? desktopAccentColor_.name(QColor::HexRgb) : QString());
    s.setValue(QStringLiteral("FollowNoctaliaTheme"), followNoctaliaTheme_);
    s.setValue(QStringLiteral("ThemePalettePath"), themePalettePath_);
    s.setValue(QStringLiteral("MaxLabelLines"), maxLabelLines_);
    s.setValue(QStringLiteral("LabelBackdrop"), ThemePaletteParser::labelBackdropToString(labelBackdropStyle_));
    s.setValue(QStringLiteral("LabelHaloRadius"), labelHaloRadius_);
    s.setValue(QStringLiteral("LabelHaloStrength"), labelHaloStrength_);
    s.setValue(QStringLiteral("ShowUntrustedBadge"), showUntrustedBadge_);
    s.setValue(QStringLiteral("ShowSymlinkBadge"), showSymlinkBadge_);
    s.setValue(QStringLiteral("ShowTagDots"), showTagDots_);
    s.setValue(QStringLiteral("MultiScreenMode"), ScreenAssignmentResolver::policyToString(multiScreenPolicy_));
    s.setValue(QStringLiteral("Font"), desktopFont_.toString());
    s.setValue(QStringLiteral("DesktopIconSize"), desktopIconSize_);
    s.setValue(QStringLiteral("DesktopShortcuts"), desktopShortcuts_);
    s.setValue(QStringLiteral("ShowHidden"), desktopShowHidden_);
    s.setValue(QStringLiteral("HideItems"), desktopHideItems_);
    for(const QString& screenName : std::as_const(screenNames_)) {
        s.setValue(
            QStringLiteral("HideItems-%1").arg(screenName),
            desktopHideItemsOnScreens_.value(screenName, false));
    }
    s.setValue(QStringLiteral("SortOrder"), QString::fromLatin1(sortOrderToString(desktopSortOrder_)));
    s.setValue(QStringLiteral("SortColumn"), QString::fromLatin1(sortColumnToString(desktopSortColumn_)));
    s.setValue(QStringLiteral("SortFolderFirst"), desktopSortFolderFirst_);
    s.setValue(QStringLiteral("SortHiddenLast"), desktopSortHiddenLast_);
    s.setValue(QStringLiteral("NoItemTooltip"), desktopNoTooltip_);
    s.setValue(QStringLiteral("DesktopCellMargins"), desktopCellMargins_);
    const QVariantList marginList{
        workAreaMargins_.left(),
        workAreaMargins_.top(),
        workAreaMargins_.right(),
        workAreaMargins_.bottom()
    };
    s.setValue(QStringLiteral("WorkAreaMargins"), marginList);
    s.setValue(QStringLiteral("ShadowHidden"), shadowHidden_);
    s.setValue(QStringLiteral("BackupAsHidden"), backupAsHidden_);
    s.setValue(QStringLiteral("AllSticky"), allSticky_);
    s.setValue(QStringLiteral("ShowNoctaliaMenuActions"), showNoctaliaMenuActions_);
    s.endGroup();

    s.beginGroup(QStringLiteral("Layout"));
    s.setValue(QStringLiteral("Anchor"), layoutAnchorToString(layoutAnchor_));
    s.setValue(QStringLiteral("ArrangeMode"), arrangeModeToString(arrangeMode_));
    s.setValue(QStringLiteral("UseStacks"), useStacks_);
    s.setValue(QStringLiteral("StackGroupBy"), StackClassifier::stackGroupByToString(stackGroupBy_));
    s.endGroup();

    s.beginGroup(QStringLiteral("Wayland"));
    s.setValue(QStringLiteral("Layer"), surfaceLayerToString(surfaceLayer_));
    s.setValue(QStringLiteral("Namespace"), layerNamespace_);
    s.setValue(QStringLiteral("RespectExclusiveZones"), respectExclusiveZones_);
    s.setValue(QStringLiteral("KeyboardInteractivity"), keyboardFocusModeToString(keyboardFocusMode_));
    s.setValue(QStringLiteral("AvoidNoctaliaWidgets"), avoidNoctaliaWidgets_);
    s.setValue(QStringLiteral("PassthroughWidgetInput"), passthroughWidgetInput_);
    s.setValue(QStringLiteral("WidgetAvoidancePadding"), widgetAvoidancePadding_);
    s.endGroup();

    s.beginGroup(QStringLiteral("Volumes"));
    s.setValue(QStringLiteral("ShowHardDisks"), showHardDisks_);
    s.setValue(QStringLiteral("ShowExternalDisks"), showExternalDisks_);
    s.setValue(QStringLiteral("ShowRemovableMedia"), showRemovableMedia_);
    s.setValue(QStringLiteral("ShowConnectedServers"), showConnectedServers_);
    s.setValue(QStringLiteral("VolumesFirst"), volumesFirst_);
    s.endGroup();

    s.beginGroup(QStringLiteral("Thumbnail"));
    s.setValue(QStringLiteral("ShowThumbnails"), showThumbnails_);
    s.setValue(QStringLiteral("MaxThumbnailFileSize"), maxThumbnailFileSize());
    s.setValue(QStringLiteral("MaxExternalThumbnailFileSize"), maxExternalThumbnailFileSize());
    s.setValue(QStringLiteral("ThumbnailLocalFilesOnly"), thumbnailLocalFilesOnly());
    s.endGroup();

    s.beginGroup(QStringLiteral("Shortcuts"));
    s.remove(QString());
    for(auto it = customShortcuts_.constBegin(); it != customShortcuts_.constEnd(); ++it) {
        s.setValue(it.key(), it.value());
    }
    s.endGroup();

    s.sync();
    return s.status() == QSettings::NoError;
}

void Settings::setTerminal(const QString& terminalCommand) {
    terminal_ = terminalCommand.trimmed();
    if(!terminal_.isEmpty()) {
        Fm::setDefaultTerminal(terminal_.toStdString());
    }
}

void Settings::setDesktopIconSize(int size) {
    desktopIconSize_ = std::clamp(size, 16, 128);
}

void Settings::setMaxLabelLines(int lines) {
    maxLabelLines_ = std::clamp(lines, 1, 4);
}

void Settings::setLabelHaloRadius(int radiusPx) {
    labelHaloRadius_ = std::clamp(radiusPx, 1, 10);
}

void Settings::setLabelHaloStrength(int strengthPercent) {
    labelHaloStrength_ = std::clamp(strengthPercent, 0, 200);
}

void Settings::setSpringLoadedDelayMs(int delayMs) {
    springLoadedDelayMs_ = std::clamp(delayMs, 250, 2500);
}

bool Settings::desktopHideItems(const QString& screenName) const {
    if(screenName.isEmpty()) {
        return desktopHideItems_;
    }
    return desktopHideItemsOnScreens_.value(screenName, false);
}

void Settings::setDesktopHideItems(bool hide, const QString& screenName) {
    if(screenName.isEmpty()) {
        desktopHideItems_ = hide;
        return;
    }
    if(!screenNames_.contains(screenName)) {
        screenNames_.append(screenName);
    }
    desktopHideItemsOnScreens_.insert(screenName, hide);
}

void Settings::setDesktopCellMargins(const QSize& margins) {
    desktopCellMargins_ = margins.expandedTo(QSize(0, 0)).boundedTo(QSize(64, 64));
}

void Settings::setWorkAreaMargins(const QMargins& margins) {
    workAreaMargins_ = QMargins(
        std::clamp(margins.left(), 0, 400),
        std::clamp(margins.top(), 0, 400),
        std::clamp(margins.right(), 0, 400),
        std::clamp(margins.bottom(), 0, 400));
}

void Settings::setLayerNamespace(const QString& ns) {
    const QString cleaned = ns.trimmed();
    layerNamespace_ = cleaned.isEmpty() ? QStringLiteral("noctalia-desktop") : cleaned;
}

void Settings::setWidgetAvoidancePadding(int paddingPx) {
    widgetAvoidancePadding_ = std::clamp(paddingPx, 0, 64);
}

VolumeFilter Settings::volumeFilter() const {
    VolumeFilter filter;
    filter.showHardDisks = showHardDisks_;
    filter.showExternalDisks = showExternalDisks_;
    filter.showRemovableMedia = showRemovableMedia_;
    filter.showConnectedServers = showConnectedServers_;
    return filter;
}

void Settings::setCustomShortcut(const QString& action, const QString& portableKey) {
    if(portableKey.isEmpty()) {
        customShortcuts_.remove(action);
    }
    else {
        customShortcuts_.insert(action, portableKey);
    }
}

QString Settings::layoutAnchorToString(LayoutAnchor anchor) {
    return (anchor == LayoutAnchor::TopLeft) ? QStringLiteral("top-left") : QStringLiteral("top-right");
}

LayoutAnchor Settings::layoutAnchorFromString(const QString& str) {
    if(str.trimmed().compare(QLatin1String("top-left"), Qt::CaseInsensitive) == 0) {
        return LayoutAnchor::TopLeft;
    }
    return LayoutAnchor::TopRight;
}

QString Settings::arrangeModeToString(ArrangeMode mode) {
    switch(mode) {
    case ArrangeMode::KeepSorted:
        return QStringLiteral("keep-sorted");
    case ArrangeMode::Free:
        return QStringLiteral("free");
    case ArrangeMode::SnapToGrid:
    default:
        return QStringLiteral("snap-to-grid");
    }
}

ArrangeMode Settings::arrangeModeFromString(const QString& str) {
    const QString lowered = str.trimmed().toLower();
    if(lowered == QLatin1String("keep-sorted")) {
        return ArrangeMode::KeepSorted;
    }
    if(lowered == QLatin1String("free")) {
        return ArrangeMode::Free;
    }
    return ArrangeMode::SnapToGrid;
}

QString Settings::surfaceLayerToString(SurfaceLayer layer) {
    return (layer == SurfaceLayer::Background) ? QStringLiteral("background") : QStringLiteral("bottom");
}

SurfaceLayer Settings::surfaceLayerFromString(const QString& str) {
    if(str.trimmed().compare(QLatin1String("background"), Qt::CaseInsensitive) == 0) {
        return SurfaceLayer::Background;
    }
    return SurfaceLayer::Bottom;
}

QString Settings::keyboardFocusModeToString(KeyboardFocusMode mode) {
    return (mode == KeyboardFocusMode::None) ? QStringLiteral("none") : QStringLiteral("on-demand");
}

KeyboardFocusMode Settings::keyboardFocusModeFromString(const QString& str) {
    if(str.trimmed().compare(QLatin1String("none"), Qt::CaseInsensitive) == 0) {
        return KeyboardFocusMode::None;
    }
    return KeyboardFocusMode::OnDemand;
}

} // namespace NoctaliaDesktop
