/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "desktoppreferencesdialog.h"

#include "application.h"
#include "layoutengine.h"
#include "settings.h"
#include "shellbridge.h"
#include "surface.h"
#include "xdgdir.h"

#include <QDir>
#include <QFileDialog>
#include <QIcon>
#include <QPushButton>

#include <array>

namespace NoctaliaDesktop {

namespace {
constexpr std::array<int, 9> kIconSizes = {128, 96, 72, 64, 48, 36, 32, 24, 20};
} // namespace

DesktopPreferencesDialog::DesktopPreferencesDialog(QWidget* parent, Qt::WindowFlags f)
    : QDialog(parent, f),
      ui_(),
      uiDesktopFolder_(),
      editDesktopFolderEnabled_(false),
      desktopFolderWidget_(nullptr),
      desktopFolder_() {

    setAttribute(Qt::WA_DeleteOnClose);

    const Settings& settings = static_cast<Application*>(qApp)->settings();
    ui_.setupUi(this);

    // General tab
    int selectedSizeIdx = 3; // 64x64 fallback
    for(int i = 0; i < static_cast<int>(kIconSizes.size()); ++i) {
        const int sz = kIconSizes[static_cast<size_t>(i)];
        ui_.iconSize->addItem(QStringLiteral("%1 x %1").arg(sz), sz);
        if(settings.desktopIconSize() == sz) {
            selectedSizeIdx = i;
        }
    }
    ui_.iconSize->setCurrentIndex(selectedSizeIdx);
    ui_.maxLabelLines->setValue(settings.maxLabelLines());
    ui_.showSymlinkBadge->setChecked(settings.showSymlinkBadge());
    ui_.showUntrustedBadge->setChecked(settings.showUntrustedBadge());

    ui_.font->setFont(settings.desktopFont());
    ui_.textColor->setColor(settings.desktopFgColor());
    ui_.shadowColor->setColor(settings.desktopShadowColor());
    ui_.followNoctaliaTheme->setChecked(settings.followNoctaliaTheme());
    ui_.themePalettePath->setText(settings.themePalettePath());
    const bool hasCustomAccent = settings.desktopAccentColor().isValid();
    ui_.useCustomAccent->setChecked(hasCustomAccent);
    ui_.accentColor->setColor(
        hasCustomAccent
            ? settings.desktopAccentColor()
            : static_cast<Application*>(qApp)->theme().accentColor);

    connect(ui_.followNoctaliaTheme, &QCheckBox::toggled, this, &DesktopPreferencesDialog::updateThemeControlStates);
    connect(ui_.useCustomAccent, &QCheckBox::toggled, this, &DesktopPreferencesDialog::updateThemeControlStates);
    connect(ui_.browsePalettePath, &QPushButton::clicked, this, &DesktopPreferencesDialog::onBrowsePalettePathClicked);
    updateThemeControlStates();
    refreshThemeStatusLabel();

    ui_.showThumbnails->setChecked(settings.showThumbnails());
    ui_.singleClick->setChecked(settings.singleClick());
    ui_.returnKeyRenames->setChecked(settings.returnKeyRenames());
    ui_.clickLabelToRename->setChecked(settings.clickLabelToRename());

    const bool hasNoctalia = NoctaliaBridge::isAvailable();
    ui_.openNoctaliaWallpaper->setEnabled(hasNoctalia);
    connect(ui_.openNoctaliaWallpaper, &QPushButton::clicked, this, [] {
        NoctaliaBridge::openWallpaperPicker();
    });

    // Layout & Wayland tab
    ui_.layoutAnchor->addItem(tr("Top-Right (macOS style)"), static_cast<int>(LayoutAnchor::TopRight));
    ui_.layoutAnchor->addItem(tr("Top-Left (Classic)"), static_cast<int>(LayoutAnchor::TopLeft));
    ui_.layoutAnchor->setCurrentIndex(settings.layoutAnchor() == LayoutAnchor::TopLeft ? 1 : 0);

    ui_.arrangeMode->addItem(tr("Snap to Grid"), static_cast<int>(ArrangeMode::SnapToGrid));
    ui_.arrangeMode->addItem(tr("Keep Sorted"), static_cast<int>(ArrangeMode::KeepSorted));
    ui_.arrangeMode->addItem(tr("Free Placement"), static_cast<int>(ArrangeMode::Free));
    const int arrangeIdx = ui_.arrangeMode->findData(static_cast<int>(settings.arrangeMode()));
    ui_.arrangeMode->setCurrentIndex(arrangeIdx >= 0 ? arrangeIdx : 0);
    connect(ui_.arrangeMode, &QComboBox::currentIndexChanged, this, &DesktopPreferencesDialog::onArrangeModeChanged);

    ui_.allSticky->setChecked(settings.allSticky());
    onArrangeModeChanged(ui_.arrangeMode->currentIndex());

    ui_.hMargin->setValue(settings.desktopCellMargins().width());
    ui_.vMargin->setValue(settings.desktopCellMargins().height());
    connect(ui_.lockMargins, &QAbstractButton::clicked, this, &DesktopPreferencesDialog::lockMargins);

    ui_.leftMargin->setValue(settings.workAreaMargins().left());
    ui_.topMargin->setValue(settings.workAreaMargins().top());
    ui_.rightMargin->setValue(settings.workAreaMargins().right());
    ui_.bottomMargin->setValue(settings.workAreaMargins().bottom());

    ui_.surfaceLayer->addItem(tr("Bottom (recommended: above Noctalia wallpaper)"), static_cast<int>(SurfaceLayer::Bottom));
    ui_.surfaceLayer->addItem(tr("Background"), static_cast<int>(SurfaceLayer::Background));
    ui_.surfaceLayer->setCurrentIndex(settings.surfaceLayer() == SurfaceLayer::Background ? 1 : 0);

    ui_.keyboardFocus->addItem(tr("On Demand (supports keyboard navigation & shortcuts)"), static_cast<int>(KeyboardFocusMode::OnDemand));
    ui_.keyboardFocus->addItem(tr("None"), static_cast<int>(KeyboardFocusMode::None));
    ui_.keyboardFocus->setCurrentIndex(settings.keyboardFocusMode() == KeyboardFocusMode::None ? 1 : 0);

    ui_.layerNamespace->setText(settings.layerNamespace());
    ui_.respectExclusiveZones->setChecked(settings.respectExclusiveZones());
    ui_.avoidNoctaliaWidgets->setChecked(settings.avoidNoctaliaWidgets());
    ui_.passthroughWidgetInput->setChecked(settings.passthroughWidgetInput());
    if(!DesktopSurface::supportsInputRegionPassthrough()) {
        ui_.passthroughWidgetInput->setText(
            tr("Pass pointer clicks through Noctalia widget areas (unavailable in this build)"));
        ui_.passthroughWidgetInput->setEnabled(false);
    }
    ui_.widgetAvoidancePadding->setValue(settings.widgetAvoidancePadding());

    // Advanced tab
    const QStringList ds = settings.desktopShortcuts();
    ui_.homeBox->setChecked(ds.contains(QLatin1String("Home")));
    ui_.trashBox->setChecked(ds.contains(QLatin1String("Trash")));
    ui_.computerBox->setChecked(ds.contains(QLatin1String("Computer")));
    ui_.networkBox->setChecked(ds.contains(QLatin1String("Network")));
    ui_.networkBox->setIcon(QIcon::fromTheme(
        QStringLiteral("network"),
        QIcon::fromTheme(QStringLiteral("folder-network"))));

    ui_.showHardDisks->setChecked(settings.showHardDisks());
    ui_.showExternalDisks->setChecked(settings.showExternalDisks());
    ui_.showRemovableMedia->setChecked(settings.showRemovableMedia());
    ui_.showConnectedServers->setChecked(settings.showConnectedServers());
    ui_.volumesFirst->setChecked(settings.volumesFirst());

    ui_.fileManagerEdit->setText(settings.fileManager());
    ui_.terminalEdit->setText(settings.terminal());
    ui_.quickLookEdit->setText(settings.quickLookCommand());
    ui_.noItemTooltip->setChecked(settings.desktopNoTooltip());
    ui_.showNoctaliaMenuActions->setChecked(settings.showNoctaliaMenuActions());

    connect(
        ui_.buttonBox->button(QDialogButtonBox::Apply),
        &QPushButton::clicked,
        this,
        &DesktopPreferencesDialog::onApplyClicked);

    resize(sizeHint());
}

DesktopPreferencesDialog::~DesktopPreferencesDialog() = default;

void DesktopPreferencesDialog::setupDesktopFolderUi() {
    if(desktopFolderWidget_) {
        return;
    }
    desktopFolderWidget_ = new QWidget(this);
    uiDesktopFolder_.setupUi(desktopFolderWidget_);
    ui_.advancedPageLayout->insertWidget(2, desktopFolderWidget_);
    uiDesktopFolder_.verticalLayout->setContentsMargins(0, 0, 0, 0);

    desktopFolder_ = XdgDir::readDesktopDir();
    uiDesktopFolder_.desktopFolder->setText(desktopFolder_);
    uiDesktopFolder_.desktopFolder->setToolTip(tr("Directory monitored for desktop icons (XDG_DESKTOP_DIR)."));

    connect(
        uiDesktopFolder_.browseDesktopFolder,
        &QPushButton::clicked,
        this,
        &DesktopPreferencesDialog::onBrowseDesktopFolderClicked);
}

void DesktopPreferencesDialog::lockMargins(bool lock) {
    ui_.vMargin->setDisabled(lock);
    if(lock) {
        ui_.vMargin->setValue(ui_.hMargin->value());
        connect(ui_.hMargin, &QSpinBox::valueChanged, ui_.vMargin, &QSpinBox::setValue);
    }
    else {
        disconnect(ui_.hMargin, &QSpinBox::valueChanged, ui_.vMargin, &QSpinBox::setValue);
    }
}

void DesktopPreferencesDialog::onArrangeModeChanged(int index) {
    const auto mode = static_cast<ArrangeMode>(ui_.arrangeMode->itemData(index).toInt());
    ui_.allSticky->setEnabled(mode != ArrangeMode::KeepSorted);
}

void DesktopPreferencesDialog::updateThemeControlStates() {
    const bool follow = ui_.followNoctaliaTheme->isChecked();
    ui_.themePalettePath->setEnabled(follow);
    ui_.browsePalettePath->setEnabled(follow);
    ui_.accentColor->setEnabled(ui_.useCustomAccent->isChecked());
}

void DesktopPreferencesDialog::refreshThemeStatusLabel() {
    const auto* app = static_cast<Application*>(qApp);
    if(!app) {
        return;
    }
    const DesktopTheme& t = app->theme();
    const QString modeStr = t.isDark ? tr("dark") : tr("light");
    const QString file = app->themeManager().activePaletteFile();
    if(!file.isEmpty()) {
        ui_.themeStatusLabel->setText(
            tr("Active theme: %1 (%2) — %3").arg(t.source, modeStr, file));
    }
    else {
        ui_.themeStatusLabel->setText(
            tr("Active theme: %1 (%2, accent %3)")
                .arg(t.source, modeStr, t.accentColor.name(QColor::HexRgb)));
    }
}

void DesktopPreferencesDialog::onBrowsePalettePathClicked() {
    const QString path = QFileDialog::getOpenFileName(
        this,
        tr("Select Noctalia Palette JSON"),
        ui_.themePalettePath->text().isEmpty() ? QDir::homePath() : ui_.themePalettePath->text(),
        tr("JSON Files (*.json);;All Files (*)"));
    if(!path.isEmpty()) {
        ui_.themePalettePath->setText(path);
    }
}

void DesktopPreferencesDialog::applySettings() {
    Settings& settings = static_cast<Application*>(qApp)->settings();

    if(editDesktopFolderEnabled_ && desktopFolderWidget_) {
        const QString newDir = uiDesktopFolder_.desktopFolder->text().trimmed();
        if(!newDir.isEmpty() && newDir != desktopFolder_) {
            if(XdgDir::setDesktopDir(newDir)) {
                desktopFolder_ = XdgDir::readDesktopDir();
            }
        }
    }

    settings.setDesktopIconSize(ui_.iconSize->currentData().toInt());
    settings.setMaxLabelLines(ui_.maxLabelLines->value());
    settings.setShowSymlinkBadge(ui_.showSymlinkBadge->isChecked());
    settings.setShowUntrustedBadge(ui_.showUntrustedBadge->isChecked());
    settings.setDesktopFont(ui_.font->font());
    settings.setDesktopFgColor(ui_.textColor->color());
    settings.setDesktopShadowColor(ui_.shadowColor->color());
    settings.setFollowNoctaliaTheme(ui_.followNoctaliaTheme->isChecked());
    settings.setThemePalettePath(ui_.themePalettePath->text());
    settings.setDesktopAccentColor(ui_.useCustomAccent->isChecked() ? ui_.accentColor->color() : QColor());
    settings.setShowThumbnails(ui_.showThumbnails->isChecked());
    settings.setSingleClick(ui_.singleClick->isChecked());
    settings.setReturnKeyRenames(ui_.returnKeyRenames->isChecked());
    settings.setClickLabelToRename(ui_.clickLabelToRename->isChecked());

    settings.setLayoutAnchor(static_cast<LayoutAnchor>(ui_.layoutAnchor->currentData().toInt()));
    settings.setArrangeMode(static_cast<ArrangeMode>(ui_.arrangeMode->currentData().toInt()));
    settings.setAllSticky(ui_.allSticky->isChecked());
    settings.setDesktopCellMargins(QSize(ui_.hMargin->value(), ui_.vMargin->value()));
    settings.setWorkAreaMargins(QMargins(
        ui_.leftMargin->value(),
        ui_.topMargin->value(),
        ui_.rightMargin->value(),
        ui_.bottomMargin->value()));

    settings.setSurfaceLayer(static_cast<SurfaceLayer>(ui_.surfaceLayer->currentData().toInt()));
    settings.setKeyboardFocusMode(static_cast<KeyboardFocusMode>(ui_.keyboardFocus->currentData().toInt()));
    settings.setLayerNamespace(ui_.layerNamespace->text());
    settings.setRespectExclusiveZones(ui_.respectExclusiveZones->isChecked());
    settings.setAvoidNoctaliaWidgets(ui_.avoidNoctaliaWidgets->isChecked());
    if(DesktopSurface::supportsInputRegionPassthrough()) {
        settings.setPassthroughWidgetInput(ui_.passthroughWidgetInput->isChecked());
    }
    settings.setWidgetAvoidancePadding(ui_.widgetAvoidancePadding->value());

    QStringList shortcuts;
    if(ui_.homeBox->isChecked()) {
        shortcuts << QStringLiteral("Home");
    }
    if(ui_.trashBox->isChecked()) {
        shortcuts << QStringLiteral("Trash");
    }
    if(ui_.computerBox->isChecked()) {
        shortcuts << QStringLiteral("Computer");
    }
    if(ui_.networkBox->isChecked()) {
        shortcuts << QStringLiteral("Network");
    }
    settings.setDesktopShortcuts(shortcuts);

    settings.setShowHardDisks(ui_.showHardDisks->isChecked());
    settings.setShowExternalDisks(ui_.showExternalDisks->isChecked());
    settings.setShowRemovableMedia(ui_.showRemovableMedia->isChecked());
    settings.setShowConnectedServers(ui_.showConnectedServers->isChecked());
    settings.setVolumesFirst(ui_.volumesFirst->isChecked());

    settings.setFileManager(ui_.fileManagerEdit->text());
    settings.setTerminal(ui_.terminalEdit->text());
    settings.setQuickLookCommand(ui_.quickLookEdit->text());
    settings.setDesktopNoTooltip(ui_.noItemTooltip->isChecked());
    settings.setShowNoctaliaMenuActions(ui_.showNoctaliaMenuActions->isChecked());

    settings.save();
}

void DesktopPreferencesDialog::onApplyClicked() {
    applySettings();
    static_cast<Application*>(qApp)->updateDesktopsFromSettings(true);
    refreshThemeStatusLabel();
}

void DesktopPreferencesDialog::accept() {
    applySettings();
    static_cast<Application*>(qApp)->updateDesktopsFromSettings(true);
    QDialog::accept();
}

void DesktopPreferencesDialog::onBrowseDesktopFolderClicked() {
    QFileDialog dlg(this);
    dlg.setAcceptMode(QFileDialog::AcceptOpen);
    dlg.setFileMode(QFileDialog::Directory);
    dlg.setOption(QFileDialog::ShowDirsOnly);
    dlg.setDirectory(uiDesktopFolder_.desktopFolder->text());
    if(dlg.exec() == QDialog::Accepted) {
        const QStringList selected = dlg.selectedFiles();
        if(!selected.isEmpty()) {
            uiDesktopFolder_.desktopFolder->setText(selected.constFirst());
        }
    }
}

void DesktopPreferencesDialog::selectPage(const QString& name) {
    if(name.isEmpty()) {
        return;
    }
    if(QWidget* page = findChild<QWidget*>(name + QStringLiteral("Page"))) {
        ui_.tabWidget->setCurrentWidget(page);
    }
}

void DesktopPreferencesDialog::setEditDesktopFolder(bool enabled) {
    editDesktopFolderEnabled_ = enabled;
    if(editDesktopFolderEnabled_) {
        setupDesktopFolderUi();
    }
}

} // namespace NoctaliaDesktop
