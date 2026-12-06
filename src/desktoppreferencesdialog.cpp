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
#include "phase5core.h"
#include "settings.h"
#include "shellbridge.h"
#include "stackmodel.h"
#include "surface.h"
#include "xdgdir.h"

#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QGuiApplication>
#include <QIcon>
#include <QLayout>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QShowEvent>
#include <QStyle>
#include <QTabBar>

#include <algorithm>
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
      initialSizeApplied_(false),
      desktopFolderWidget_(nullptr),
      desktopFolder_(),
      tabContentWidgets_() {

    setAttribute(Qt::WA_DeleteOnClose);
    setSizeGripEnabled(true);

    const Settings& settings = static_cast<Application*>(qApp)->settings();
    ui_.setupUi(this);
    if(ui_.rootLayout) {
        ui_.rootLayout->setSizeConstraint(QLayout::SetDefaultConstraint);
    }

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
    ui_.showTagDots->setChecked(settings.showTagDots());

    ui_.font->setFont(settings.desktopFont());
    ui_.textColor->setColor(settings.desktopFgColor());
    ui_.shadowColor->setColor(settings.desktopShadowColor());
    ui_.labelBackdrop->addItem(tr("Adaptive contrast pill (recommended)"), static_cast<int>(LabelBackdropStyle::ScrimPill));
    ui_.labelBackdrop->addItem(tr("Noctalia glass pill (follows light/dark)"), static_cast<int>(LabelBackdropStyle::ThemePill));
    ui_.labelBackdrop->addItem(tr("Soft 360° blur halo (borderless)"), static_cast<int>(LabelBackdropStyle::Halo));
    const int backdropIdx = ui_.labelBackdrop->findData(static_cast<int>(settings.labelBackdropStyle()));
    ui_.labelBackdrop->setCurrentIndex(backdropIdx >= 0 ? backdropIdx : 0);

    ui_.haloRadiusSlider->setValue(settings.labelHaloRadius());
    ui_.haloRadius->setValue(settings.labelHaloRadius());
    connect(ui_.haloRadiusSlider, &QSlider::valueChanged, ui_.haloRadius, &QSpinBox::setValue);
    connect(ui_.haloRadius, &QSpinBox::valueChanged, ui_.haloRadiusSlider, &QSlider::setValue);

    ui_.haloStrengthSlider->setValue(settings.labelHaloStrength());
    ui_.haloStrength->setValue(settings.labelHaloStrength());
    connect(ui_.haloStrengthSlider, &QSlider::valueChanged, ui_.haloStrength, &QSpinBox::setValue);
    connect(ui_.haloStrength, &QSpinBox::valueChanged, ui_.haloStrengthSlider, &QSlider::setValue);

    connect(ui_.labelBackdrop, &QComboBox::currentIndexChanged, this, &DesktopPreferencesDialog::updateThemeControlStates);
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
    ui_.springLoadedFolders->setChecked(settings.springLoadedFolders());
    ui_.springLoadedNewWindow->setChecked(settings.springLoadedNewWindow());
    ui_.springLoadedNewWindow->setEnabled(settings.springLoadedFolders());
    ui_.springLoadedDelay->setValue(settings.springLoadedDelayMs());
    ui_.springLoadedDelayLabel->setEnabled(settings.springLoadedFolders());
    ui_.springLoadedDelay->setEnabled(settings.springLoadedFolders());
    connect(ui_.springLoadedFolders, &QCheckBox::toggled, this, [this](bool enabled) {
        ui_.springLoadedNewWindow->setEnabled(enabled);
        ui_.springLoadedDelayLabel->setEnabled(enabled);
        ui_.springLoadedDelay->setEnabled(enabled);
    });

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

    ui_.useStacks->setChecked(settings.useStacks());
    ui_.stackGroupBy->addItem(tr("Kind (Images, PDFs, Documents, Apps...)"), static_cast<int>(StackGroupBy::Kind));
    ui_.stackGroupBy->addItem(tr("Date Modified"), static_cast<int>(StackGroupBy::DateModified));
    ui_.stackGroupBy->addItem(tr("Date Created"), static_cast<int>(StackGroupBy::DateCreated));
    ui_.stackGroupBy->addItem(tr("Tags (user.xdg.tags)"), static_cast<int>(StackGroupBy::Tags));
    const int stackIdx = ui_.stackGroupBy->findData(static_cast<int>(settings.stackGroupBy()));
    ui_.stackGroupBy->setCurrentIndex(stackIdx >= 0 ? stackIdx : 0);
    connect(ui_.useStacks, &QCheckBox::toggled, this, [this](bool) {
        onArrangeModeChanged(ui_.arrangeMode->currentIndex());
    });
    onArrangeModeChanged(ui_.arrangeMode->currentIndex());

    ui_.multiScreenMode->addItem(
        tr("Independent per display (recommended)"),
        static_cast<int>(MultiScreenPolicy::Independent));
    ui_.multiScreenMode->addItem(
        tr("Primary display only"),
        static_cast<int>(MultiScreenPolicy::PrimaryOnly));
    ui_.multiScreenMode->addItem(
        tr("Mirror on all displays"),
        static_cast<int>(MultiScreenPolicy::Mirror));
    const int multiIdx = ui_.multiScreenMode->findData(static_cast<int>(settings.multiScreenPolicy()));
    ui_.multiScreenMode->setCurrentIndex(multiIdx >= 0 ? multiIdx : 0);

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

    // Allow long combo box descriptions to expand when space is available while still
    // shrinking cleanly when narrowing the dialog.
    for(QComboBox* box : {ui_.labelBackdrop, ui_.layoutAnchor, ui_.arrangeMode, ui_.stackGroupBy, ui_.multiScreenMode, ui_.surfaceLayer, ui_.keyboardFocus}) {
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(16);
        box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    // Wrap each tab page in a frameless QScrollArea so the dialog stays freely resizable
    // and vertically/horizontally scrollable on compact or scaled displays.
    wrapTabPagesInScrollAreas();
    setMinimumSize(400, 300);

    connect(
        ui_.buttonBox->button(QDialogButtonBox::Apply),
        &QPushButton::clicked,
        this,
        &DesktopPreferencesDialog::onApplyClicked);

    applyInitialWindowSize();
}

DesktopPreferencesDialog::~DesktopPreferencesDialog() = default;

void DesktopPreferencesDialog::wrapTabPagesInScrollAreas() {
    tabContentWidgets_.clear();
    const int initialIndex = ui_.tabWidget->currentIndex();
    const int tabCount = ui_.tabWidget->count();
    ui_.tabWidget->setMinimumSize(0, 0);

    for(int i = 0; i < tabCount; ++i) {
        QWidget* content = ui_.tabWidget->widget(i);
        if(!content) {
            continue;
        }
        const QString title = ui_.tabWidget->tabText(i);
        const QIcon icon = ui_.tabWidget->tabIcon(i);
        const QString tip = ui_.tabWidget->tabToolTip(i);
        const QString origName = content->objectName();

        ui_.tabWidget->removeTab(i);

        content->setObjectName(origName + QStringLiteral("Content"));
        // Keep the inherited QPalette::Window intact: setting Qt::transparent (#00000000)
        // propagates down to child QGroupBoxes and makes Darkly/Lightly blend dark blurry frames.
        // setAutoFillBackground(false) alone lets the QTabWidget pane show cleanly behind children.
        content->setAutoFillBackground(false);
        content->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);

        auto* scrollArea = new QScrollArea(ui_.tabWidget);
        scrollArea->setObjectName(origName);
        scrollArea->setFrameShape(QFrame::NoFrame);
        scrollArea->setWidgetResizable(true);
        scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scrollArea->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
        scrollArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        scrollArea->setMinimumSize(0, 0);
        scrollArea->setAutoFillBackground(false);
        if(QWidget* vp = scrollArea->viewport()) {
            vp->setAutoFillBackground(false);
        }

        scrollArea->setWidget(content);
        content->show();
        installWheelGuards(content);
        tabContentWidgets_.append(content);

        ui_.tabWidget->insertTab(i, scrollArea, icon, title);
        if(!tip.isEmpty()) {
            ui_.tabWidget->setTabToolTip(i, tip);
        }
    }

    if(initialIndex >= 0 && initialIndex < ui_.tabWidget->count()) {
        ui_.tabWidget->setCurrentIndex(initialIndex);
    }
}

void DesktopPreferencesDialog::installWheelGuards(QWidget* root) {
    if(!root) {
        return;
    }
    const auto combos = root->findChildren<QComboBox*>();
    for(QComboBox* combo : combos) {
        combo->setFocusPolicy(Qt::StrongFocus);
        combo->installEventFilter(this);
    }
    const auto spins = root->findChildren<QAbstractSpinBox*>();
    for(QAbstractSpinBox* spin : spins) {
        spin->setFocusPolicy(Qt::StrongFocus);
        spin->installEventFilter(this);
    }
    const auto sliders = root->findChildren<QAbstractSlider*>();
    for(QAbstractSlider* slider : sliders) {
        slider->setFocusPolicy(Qt::StrongFocus);
        slider->installEventFilter(this);
    }
}

bool DesktopPreferencesDialog::eventFilter(QObject* watched, QEvent* event) {
    if(event && event->type() == QEvent::Wheel) {
        if(auto* w = qobject_cast<QWidget*>(watched)) {
            if((qobject_cast<QComboBox*>(w) || qobject_cast<QAbstractSpinBox*>(w) || qobject_cast<QAbstractSlider*>(w))
               && !w->hasFocus()) {
                // Forward wheel events to the enclosing QScrollArea instead of mutating unfocused controls.
                event->ignore();
                return true;
            }
        }
    }
    return QDialog::eventFilter(watched, event);
}

void DesktopPreferencesDialog::applyInitialWindowSize() {
    int maxContentW = 520;
    int maxContentH = 440;
    for(QWidget* content : std::as_const(tabContentWidgets_)) {
        if(!content) {
            continue;
        }
        const QSize hint = content->sizeHint();
        maxContentW = std::max(maxContentW, hint.width());
        maxContentH = std::max(maxContentH, hint.height());
    }

    const int scrollExtent = style() ? style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, this) : 16;
    const QMargins rootMargins = ui_.rootLayout ? ui_.rootLayout->contentsMargins() : QMargins(12, 12, 12, 12);
    const int tabBarH = (ui_.tabWidget && ui_.tabWidget->tabBar())
                            ? ui_.tabWidget->tabBar()->sizeHint().height()
                            : 32;
    const int buttonsH = ui_.buttonBox ? ui_.buttonBox->sizeHint().height() : 36;

    const int desiredW = maxContentW + scrollExtent + rootMargins.left() + rootMargins.right() + 24;
    const int desiredH = maxContentH + tabBarH + buttonsH + rootMargins.top() + rootMargins.bottom() + 40;

    QScreen* scr = screen() ? screen() : QGuiApplication::primaryScreen();
    const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1280, 720);
    const int maxAllowedW = std::max(minimumWidth(), std::min(760, (avail.width() * 82) / 100));
    const int maxAllowedH = std::max(minimumHeight(), std::min(600, (avail.height() * 75) / 100));

    resize(
        std::clamp(desiredW, minimumWidth(), maxAllowedW),
        std::clamp(desiredH, minimumHeight(), maxAllowedH));
}

void DesktopPreferencesDialog::showEvent(QShowEvent* event) {
    if(!initialSizeApplied_) {
        applyInitialWindowSize();
        initialSizeApplied_ = true;
    }
    QDialog::showEvent(event);
}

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

    installWheelGuards(desktopFolderWidget_);
    if(!initialSizeApplied_) {
        applyInitialWindowSize();
    }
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
    const bool stacksOn = ui_.useStacks->isChecked();
    const auto mode = static_cast<ArrangeMode>(ui_.arrangeMode->itemData(index).toInt());
    ui_.arrangeMode->setEnabled(!stacksOn);
    ui_.allSticky->setEnabled(!stacksOn && mode != ArrangeMode::KeepSorted);
    ui_.stackGroupBy->setEnabled(stacksOn);
}

void DesktopPreferencesDialog::updateThemeControlStates() {
    const bool follow = ui_.followNoctaliaTheme->isChecked();
    const bool isHalo = static_cast<LabelBackdropStyle>(ui_.labelBackdrop->currentData().toInt())
                        == LabelBackdropStyle::Halo;
    ui_.haloRadiusLabel->setEnabled(isHalo);
    ui_.haloRadiusSlider->setEnabled(isHalo);
    ui_.haloRadius->setEnabled(isHalo);
    ui_.haloStrengthLabel->setEnabled(isHalo);
    ui_.haloStrengthSlider->setEnabled(isHalo);
    ui_.haloStrength->setEnabled(isHalo);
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
    QString sourceStr = t.source;
    if(t.source == QLatin1String("qt-palette")) {
        sourceStr = tr("Qt palette");
    }
    else if(t.source == QLatin1String("custom")) {
        sourceStr = tr("Custom");
    }
    else if(t.source == QLatin1String("noctalia-json")
            || t.source.startsWith(QLatin1String("noctalia-json-"))) {
        sourceStr = tr("Noctalia palette");
    }
    else if(t.source == QLatin1String("pywal-json")) {
        sourceStr = tr("pywal palette");
    }
    else if(t.source == QLatin1String("default")) {
        sourceStr = tr("Default");
    }
    const QString modeStr = t.isDark ? tr("dark") : tr("light");
    const QString file = app->themeManager().activePaletteFile();
    if(!file.isEmpty()) {
        ui_.themeStatusLabel->setText(
            tr("Active theme: %1 (%2) — %3").arg(sourceStr, modeStr, file));
    }
    else {
        ui_.themeStatusLabel->setText(
            tr("Active theme: %1 (%2, accent %3)")
                .arg(sourceStr, modeStr, t.accentColor.name(QColor::HexRgb)));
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
    settings.setShowTagDots(ui_.showTagDots->isChecked());
    settings.setDesktopFont(ui_.font->font());
    settings.setDesktopFgColor(ui_.textColor->color());
    settings.setDesktopShadowColor(ui_.shadowColor->color());
    settings.setLabelBackdropStyle(static_cast<LabelBackdropStyle>(ui_.labelBackdrop->currentData().toInt()));
    settings.setLabelHaloRadius(ui_.haloRadius->value());
    settings.setLabelHaloStrength(ui_.haloStrength->value());
    settings.setFollowNoctaliaTheme(ui_.followNoctaliaTheme->isChecked());
    settings.setThemePalettePath(ui_.themePalettePath->text());
    settings.setDesktopAccentColor(ui_.useCustomAccent->isChecked() ? ui_.accentColor->color() : QColor());
    settings.setShowThumbnails(ui_.showThumbnails->isChecked());
    settings.setSingleClick(ui_.singleClick->isChecked());
    settings.setReturnKeyRenames(ui_.returnKeyRenames->isChecked());
    settings.setClickLabelToRename(ui_.clickLabelToRename->isChecked());
    settings.setSpringLoadedFolders(ui_.springLoadedFolders->isChecked());
    settings.setSpringLoadedNewWindow(ui_.springLoadedNewWindow->isChecked());
    settings.setSpringLoadedDelayMs(ui_.springLoadedDelay->value());

    settings.setLayoutAnchor(static_cast<LayoutAnchor>(ui_.layoutAnchor->currentData().toInt()));
    settings.setArrangeMode(static_cast<ArrangeMode>(ui_.arrangeMode->currentData().toInt()));
    settings.setAllSticky(ui_.allSticky->isChecked());
    settings.setUseStacks(ui_.useStacks->isChecked());
    settings.setStackGroupBy(static_cast<StackGroupBy>(ui_.stackGroupBy->currentData().toInt()));
    settings.setMultiScreenPolicy(static_cast<MultiScreenPolicy>(ui_.multiScreenMode->currentData().toInt()));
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
