/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "application.h"

#include "desktopadaptor.h"
#include "desktoppreferencesdialog.h"
#include "desktopwindow.h"
#include "launcher.h"
#include "surface.h"
#include "xdgdir.h"

#include <QAbstractItemView>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCommonStyle>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileSystemWatcher>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QPen>
#include <QScreen>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QStyleOption>
#include <QUrl>

#include <csignal>
#include <sys/socket.h>
#include <unistd.h>

#include <libfm-qt6/core/terminal.h>

namespace NoctaliaDesktop {

namespace {

constexpr const char* kDBusServiceName = "org.noctalia.Desktop";
constexpr const char* kDBusObjectPath = "/Desktop";
constexpr const char* kDBusInterfaceName = "org.noctalia.Desktop";

int g_signalFd[2] = {-1, -1};

void posixSignalHandler(int) {
    if(g_signalFd[0] >= 0) {
        const char byte = 1;
        const auto written = ::write(g_signalFd[0], &byte, sizeof(byte));
        Q_UNUSED(written);
    }
}

QString detectFallbackTerminal() {
    static const QStringList candidates = {
        QStringLiteral("ghostty"),
        QStringLiteral("kitty"),
        QStringLiteral("foot"),
        QStringLiteral("alacritty"),
        QStringLiteral("wezterm"),
        QStringLiteral("konsole"),
        QStringLiteral("gnome-terminal"),
        QStringLiteral("qterminal"),
        QStringLiteral("xfce4-terminal"),
        QStringLiteral("xterm")
    };
    for(const QString& name : candidates) {
        if(!QStandardPaths::findExecutable(name).isEmpty()) {
            return name;
        }
    }
    return QString();
}

bool isInsideTransparentCanvas(const QWidget* widget) {
    if(!widget) {
        return false;
    }
    if(widget->property(DesktopSurface::kTransparentCanvasProperty).toBool()) {
        return true;
    }
    // Independent top-level windows (QMenu, QDialog, QToolTip) return themselves from window(),
    // so only child widgets sharing the desktop layer's wl_surface match here.
    const QWidget* topWin = widget->window();
    return topWin && topWin != widget
           && topWin->property(DesktopSurface::kTransparentCanvasProperty).toBool();
}

} // namespace

int ProxyStyle::styleHint(
    StyleHint hint,
    const QStyleOption* option,
    const QWidget* widget,
    QStyleHintReturn* returnData) const {
    if(hint == QStyle::SH_ItemView_ActivateItemOnSingleClick) {
        auto* app = static_cast<Application*>(qApp);
        if(app && app->settings().singleClick()) {
            return 1;
        }
        return QCommonStyle::styleHint(hint, option, widget, returnData);
    }
    return QProxyStyle::styleHint(hint, option, widget, returnData);
}

void ProxyStyle::polish(QWidget* widget) {
    if(isInsideTransparentCanvas(widget)) {
        // Prevent blur-behind Qt styles (Darkly, Lightly, Kvantum) from attaching BlurHelper
        // to the desktop window — including when polishing internal scroll-area child widgets
        // (e.g. qt_scrollarea_hcontainer/vcontainer) whose style calls registerWidget(w->window()).
        // Independent top-level popups (QMenu, QDialog, QToolTip) keep native styling.
        QCommonStyle::polish(widget);
        return;
    }
    QProxyStyle::polish(widget);
}

void ProxyStyle::unpolish(QWidget* widget) {
    if(isInsideTransparentCanvas(widget)) {
        QCommonStyle::unpolish(widget);
        return;
    }
    QProxyStyle::unpolish(widget);
}

void ProxyStyle::drawPrimitive(
    PrimitiveElement element,
    const QStyleOption* option,
    QPainter* painter,
    const QWidget* widget) const {
    if(widget && widget->property(DesktopSurface::kTransparentCanvasProperty).toBool()) {
        switch(element) {
        case PE_Widget:
        case PE_Frame:
        case PE_FrameWindow:
        case PE_PanelScrollAreaCorner:
            return;
        default:
            break;
        }
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

void ProxyStyle::drawControl(
    ControlElement element,
    const QStyleOption* option,
    QPainter* painter,
    const QWidget* widget) const {
    if(element == CE_RubberBand && option && painter && widget) {
        const QWidget* topWin = widget->window();
        if(topWin && topWin->property(DesktopSurface::kTransparentCanvasProperty).toBool()) {
            // macOS-inspired translucent accent-tinted marquee rectangle.
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setBrush(rubberBandFill_);
            painter->setPen(QPen(rubberBandBorder_, 1.0));
            const QRectF r = QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5);
            painter->drawRoundedRect(r, 3.0, 3.0);
            painter->restore();
            return;
        }
    }
    QProxyStyle::drawControl(element, option, painter, widget);
}

Application::Application(int& argc, char** argv)
    : QApplication(argc, argv),
      isPrimaryInstance_(true),
      dbusRegistered_(false),
      libFm_(),
      settings_(),
      themeManager_(this),
      widgetTracker_(this),
      volumeSource_(this),
      screenAssignments_(this),
      proxyStyle_(nullptr),
      defaultShortcuts_(),
      profileName_(QStringLiteral("default")),
      daemonMode_(false),
      enableDesktopManager_(false),
      underWayland_(DesktopSurface::isWaylandSession()),
      cliLayerOverride_(std::nullopt),
      desktopWindows_(),
      desktopPreferencesDialog_(),
      translator_(),
      qtTranslator_(),
      userDirsWatcher_(nullptr),
      userDirsFile_(),
      userDesktopFolder_() {

    setApplicationName(QStringLiteral("noctalia-desktop"));
    setApplicationDisplayName(QStringLiteral("Noctalia Desktop"));
    setOrganizationName(QStringLiteral("Noctalia"));
    setApplicationVersion(QStringLiteral(NOCTALIA_DESKTOP_VERSION));
    setDesktopFileName(QStringLiteral("noctalia-desktop"));
    setWindowIcon(QIcon::fromTheme(QStringLiteral("user-desktop")));

    registerDBusService();
}

Application::~Application() {
    if(enableDesktopManager_) {
        for(DesktopWindow* win : std::as_const(desktopWindows_)) {
            delete win;
        }
        desktopWindows_.clear();
        enableDesktopManager_ = false;
    }

    if(g_signalFd[0] >= 0) {
        ::close(g_signalFd[0]);
        g_signalFd[0] = -1;
    }
    if(g_signalFd[1] >= 0) {
        ::close(g_signalFd[1]);
        g_signalFd[1] = -1;
    }
}

void Application::registerDBusService() {
    QDBusConnection dbus = QDBusConnection::sessionBus();
    if(!dbus.isConnected()) {
        // Allow headless / isolated invocation without crashing.
        isPrimaryInstance_ = true;
        return;
    }

    if(dbus.registerService(QLatin1String(kDBusServiceName))) {
        isPrimaryInstance_ = true;
        dbusRegistered_ = true;
        new DesktopAdaptor(this);
        dbus.registerObject(QLatin1String(kDBusObjectPath), this);
    }
    else {
        isPrimaryInstance_ = false;
    }
}

void Application::init() {
    const QLocale systemLocale = QLocale::system();
    const QString qtTransDir = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
    if(qtTranslator_.load(systemLocale, QStringLiteral("qt"), QStringLiteral("_"), qtTransDir)
       || qtTranslator_.load(systemLocale, QStringLiteral("qtbase"), QStringLiteral("_"), qtTransDir)) {
        installTranslator(&qtTranslator_);
    }

    installTranslator(libFm_.translator());

    QStringList translationDirs;
    const auto appendDir = [&translationDirs](const QString& dir) {
        const QString cleaned = QDir::cleanPath(dir);
        if(!cleaned.isEmpty() && !translationDirs.contains(cleaned)) {
            translationDirs.append(cleaned);
        }
    };
    appendDir(QCoreApplication::applicationDirPath() + QStringLiteral("/translations"));
    const QStringList xdgDirs = QStandardPaths::locateAll(
        QStandardPaths::GenericDataLocation,
        QStringLiteral("noctalia-desktop/translations"),
        QStandardPaths::LocateDirectory);
    for(const QString& dir : xdgDirs) {
        appendDir(dir);
    }
#ifdef NOCTALIA_DESKTOP_DATA_DIR
    appendDir(QStringLiteral(NOCTALIA_DESKTOP_DATA_DIR) + QStringLiteral("/translations"));
#endif
    for(const QString& dir : std::as_const(translationDirs)) {
        if(translator_.load(systemLocale, QStringLiteral("noctalia-desktop"), QStringLiteral("_"), dir)) {
            installTranslator(&translator_);
            break;
        }
    }
    setApplicationDisplayName(tr("Noctalia Desktop"));

    if(isPrimaryInstance_) {
        proxyStyle_ = new ProxyStyle();
        setStyle(proxyStyle_);
        connect(&themeManager_, &ThemeManager::themeChanged, this, &Application::onThemeChanged);
        connect(&widgetTracker_, &WidgetTracker::widgetsChanged, this, &Application::onNoctaliaWidgetsChanged);
        connect(&volumeSource_, &VolumeSource::volumesChanged, this, &Application::onVolumesChanged);
        connect(&screenAssignments_, &ScreenAssignmentStore::assignmentsChanged, this, &Application::onScreenAssignmentsChanged);
        connect(this, &QCoreApplication::aboutToQuit, this, &Application::onAboutToQuit);
        installSignalHandlers();
        userDesktopFolder_ = XdgDir::readDesktopDir();
        initUserDirsWatch();
    }
}

int Application::exec() {
    if(!parseCommandLineArgs()) {
        return 0;
    }

    if(daemonMode_) {
        setQuitOnLastWindowClosed(false);
    }

    return QApplication::exec();
}

bool Application::parseCommandLineArgs() {
    QCommandLineParser parser;
    parser.setApplicationDescription(tr("Transparent Wayland desktop icon layer for Noctalia Shell"));
    parser.addHelpOption();
    parser.addVersionOption();

    const QCommandLineOption profileOpt(
        {QStringLiteral("p"), QStringLiteral("profile")},
        tr("Name of configuration profile"),
        tr("PROFILE"));
    const QCommandLineOption daemonOpt(
        {QStringLiteral("d"), QStringLiteral("daemon"), QStringLiteral("daemon-mode")},
        tr("Keep running even when all desktop windows are closed"));
    const QCommandLineOption quitOpt(
        {QStringLiteral("q"), QStringLiteral("quit")},
        tr("Quit running noctalia-desktop instance"));
    const QCommandLineOption desktopOpt(
        QStringLiteral("desktop"),
        tr("Enable desktop icon layer (default when invoked without actions)"));
    const QCommandLineOption desktopOffOpt(
        QStringLiteral("desktop-off"),
        tr("Disable desktop icon layer"));
    const QCommandLineOption showOpt(
        QStringLiteral("show"),
        tr("Show desktop items (optionally filtered by --screen)"));
    const QCommandLineOption hideOpt(
        QStringLiteral("hide"),
        tr("Hide desktop items (optionally filtered by --screen)"));
    const QCommandLineOption toggleOpt(
        QStringLiteral("toggle"),
        tr("Toggle desktop item visibility (optionally filtered by --screen)"));
    const QCommandLineOption cleanUpOpt(
        QStringLiteral("clean-up"),
        tr("Clear custom positions and re-arrange desktop items neatly"));
    const QCommandLineOption cleanUpByOpt(
        QStringLiteral("clean-up-by"),
        tr("One-shot arrange desktop items by criterion (name|kind|date-modified|date-created|size)"),
        tr("CRITERION"));
    const QCommandLineOption stacksOnOpt(
        QStringLiteral("stacks"),
        tr("Enable macOS-style desktop file stacks"));
    const QCommandLineOption stacksOffOpt(
        QStringLiteral("no-stacks"),
        tr("Disable desktop file stacks"));
    const QCommandLineOption toggleStacksOpt(
        QStringLiteral("toggle-stacks"),
        tr("Toggle desktop file stacks"));
    const QCommandLineOption stackGroupByOpt(
        QStringLiteral("stack-group-by"),
        tr("Set stack grouping mode (kind|date-modified|date-created|tags)"),
        tr("MODE"));
    const QCommandLineOption exclusionRectsOpt(
        QStringLiteral("set-exclusion-rects"),
        tr("Override runtime exclusion rectangles (x,y,w,h;...; empty clears; optionally with --screen)"),
        tr("SPEC"));
    const QCommandLineOption multiScreenModeOpt(
        QStringLiteral("multi-screen-mode"),
        tr("Set multi-display icon ownership policy (independent|primary-only|mirror)"),
        tr("MODE"));
    const QCommandLineOption reloadOpt(
        QStringLiteral("reload"),
        tr("Reload configuration file from disk"));
    const QCommandLineOption screenOpt(
        {QStringLiteral("s"), QStringLiteral("screen")},
        tr("Target output connector name for --show/--hide/--toggle/--clean-up/--set-exclusion-rects"),
        tr("OUTPUT"));
    const QCommandLineOption layerOpt(
        QStringLiteral("layer"),
        tr("Override Wayland layer-shell layer for this session (bottom|background)"),
        tr("LAYER"));
    const QCommandLineOption prefOpt(
        QStringLiteral("preferences"),
        tr("Open desktop preferences dialog (use --page to pick a tab)"));
    const QCommandLineOption pageOpt(
        QStringLiteral("page"),
        tr("Initial preferences tab (general|layout|advanced)"),
        tr("PAGE"),
        QStringLiteral("general"));
    const QCommandLineOption desktopPrefOpt(
        QStringLiteral("desktop-pref"),
        tr("Compatibility alias to open desktop preferences on PAGE"),
        tr("PAGE"));

    parser.addOptions({
        profileOpt,
        daemonOpt,
        quitOpt,
        desktopOpt,
        desktopOffOpt,
        showOpt,
        hideOpt,
        toggleOpt,
        cleanUpOpt,
        cleanUpByOpt,
        stacksOnOpt,
        stacksOffOpt,
        toggleStacksOpt,
        stackGroupByOpt,
        exclusionRectsOpt,
        multiScreenModeOpt,
        reloadOpt,
        screenOpt,
        layerOpt,
        prefOpt,
        pageOpt,
        desktopPrefOpt
    });

    parser.process(arguments());

    const QString targetScreen = parser.value(screenOpt).trimmed();
    const bool wantsPreferences = parser.isSet(prefOpt) || parser.isSet(desktopPrefOpt);
    const QString prefPage = parser.isSet(desktopPrefOpt)
                                 ? parser.value(desktopPrefOpt).trimmed()
                                 : parser.value(pageOpt).trimmed();

    if(!isPrimaryInstance_) {
        QDBusInterface iface(
            QLatin1String(kDBusServiceName),
            QLatin1String(kDBusObjectPath),
            QLatin1String(kDBusInterfaceName),
            QDBusConnection::sessionBus());

        if(parser.isSet(quitOpt)) {
            iface.call(QStringLiteral("quit"));
            return false;
        }
        if(parser.isSet(reloadOpt)) {
            iface.call(QStringLiteral("reload"));
        }
        if(parser.isSet(desktopOpt)) {
            iface.call(QStringLiteral("desktopManager"), true);
        }
        else if(parser.isSet(desktopOffOpt)) {
            iface.call(QStringLiteral("desktopManager"), false);
        }
        if(parser.isSet(showOpt)) {
            iface.call(QStringLiteral("setDesktopItemsVisible"), targetScreen, true);
        }
        else if(parser.isSet(hideOpt)) {
            iface.call(QStringLiteral("setDesktopItemsVisible"), targetScreen, false);
        }
        else if(parser.isSet(toggleOpt)) {
            iface.call(QStringLiteral("toggleDesktopItems"), targetScreen);
        }
        if(parser.isSet(cleanUpOpt)) {
            iface.call(QStringLiteral("cleanUp"), targetScreen);
        }
        if(parser.isSet(cleanUpByOpt)) {
            iface.call(QStringLiteral("cleanUpBy"), targetScreen, parser.value(cleanUpByOpt));
        }
        if(parser.isSet(stackGroupByOpt)) {
            iface.call(QStringLiteral("setStackGroupBy"), parser.value(stackGroupByOpt));
        }
        if(parser.isSet(stacksOnOpt)) {
            iface.call(QStringLiteral("setStacksEnabled"), true);
        }
        else if(parser.isSet(stacksOffOpt)) {
            iface.call(QStringLiteral("setStacksEnabled"), false);
        }
        else if(parser.isSet(toggleStacksOpt)) {
            iface.call(QStringLiteral("toggleStacks"));
        }
        if(parser.isSet(exclusionRectsOpt)) {
            iface.call(QStringLiteral("setExclusionRects"), targetScreen, parser.value(exclusionRectsOpt));
        }
        if(parser.isSet(multiScreenModeOpt)) {
            iface.call(QStringLiteral("setMultiScreenMode"), parser.value(multiScreenModeOpt));
        }
        if(wantsPreferences) {
            iface.call(QStringLiteral("openPreferences"), prefPage);
        }
        return false;
    }

    if(parser.isSet(quitOpt)) {
        return false;
    }

    if(parser.isSet(daemonOpt)) {
        daemonMode_ = true;
    }
    if(parser.isSet(profileOpt)) {
        profileName_ = parser.value(profileOpt).trimmed();
        if(profileName_.isEmpty()) {
            profileName_ = QStringLiteral("default");
        }
    }

    settings_.load(profileName_);
    screenAssignments_.load(profileName_);
    themeManager_.configure(settings_);
    if(proxyStyle_) {
        const DesktopTheme& t = themeManager_.theme();
        proxyStyle_->setRubberBandColors(t.rubberBandFill, t.rubberBandBorder);
    }
    syncNoctaliaServices(false);

    if(parser.isSet(exclusionRectsOpt)) {
        setExclusionRects(targetScreen, parser.value(exclusionRectsOpt));
    }

    if(parser.isSet(layerOpt)) {
        const SurfaceLayer overridden = Settings::surfaceLayerFromString(parser.value(layerOpt));
        cliLayerOverride_ = overridden;
        settings_.setSurfaceLayer(overridden);
    }

    if(settings_.useFallbackIconTheme()) {
        QIcon::setThemeName(settings_.fallbackIconThemeName());
    }

    const bool hasOnlyPref = wantsPreferences
                             && !parser.isSet(desktopOpt)
                             && !parser.isSet(showOpt)
                             && !parser.isSet(hideOpt)
                             && !parser.isSet(toggleOpt)
                             && !parser.isSet(cleanUpOpt)
                             && !parser.isSet(cleanUpByOpt)
                             && !parser.isSet(stacksOnOpt)
                             && !parser.isSet(stacksOffOpt)
                             && !parser.isSet(toggleStacksOpt)
                             && !parser.isSet(stackGroupByOpt)
                             && !parser.isSet(multiScreenModeOpt)
                             && !daemonMode_;

    bool keepRunning = false;
    if(parser.isSet(desktopOffOpt)) {
        desktopManager(false);
        keepRunning = daemonMode_;
    }
    else if(!hasOnlyPref) {
        desktopManager(true);
        keepRunning = true;
    }

    if(parser.isSet(showOpt)) {
        setDesktopItemsVisible(targetScreen, true);
    }
    else if(parser.isSet(hideOpt)) {
        setDesktopItemsVisible(targetScreen, false);
    }
    else if(parser.isSet(toggleOpt)) {
        toggleDesktopItems(targetScreen);
    }

    if(parser.isSet(stackGroupByOpt)) {
        setStackGroupBy(parser.value(stackGroupByOpt));
    }
    if(parser.isSet(stacksOnOpt)) {
        setStacksEnabled(true);
    }
    else if(parser.isSet(stacksOffOpt)) {
        setStacksEnabled(false);
    }
    else if(parser.isSet(toggleStacksOpt)) {
        toggleStacks();
    }

    if(parser.isSet(cleanUpOpt)) {
        cleanUp(targetScreen);
    }
    if(parser.isSet(cleanUpByOpt)) {
        cleanUpBy(targetScreen, parser.value(cleanUpByOpt));
    }
    if(parser.isSet(multiScreenModeOpt)) {
        setMultiScreenMode(parser.value(multiScreenModeOpt));
    }

    if(wantsPreferences) {
        openPreferences(prefPage);
        keepRunning = true;
    }

    return keepRunning;
}

void Application::initUserDirsWatch() {
    userDirsFile_ = XdgDir::userDirsFilePath();
    userDirsWatcher_ = new QFileSystemWatcher(this);
    if(QFile::exists(userDirsFile_)) {
        userDirsWatcher_->addPath(userDirsFile_);
    }
    else {
        const QString configDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
        if(QDir(configDir).exists()) {
            userDirsWatcher_->addPath(configDir);
        }
    }
    connect(userDirsWatcher_, &QFileSystemWatcher::fileChanged, this, &Application::onUserDirsChanged);
    connect(userDirsWatcher_, &QFileSystemWatcher::directoryChanged, this, &Application::onUserDirsChanged);
}

void Application::onUserDirsChanged() {
    if(userDirsWatcher_ && QFile::exists(userDirsFile_) && !userDirsWatcher_->files().contains(userDirsFile_)) {
        userDirsWatcher_->addPath(userDirsFile_);
    }

    const QString updated = XdgDir::readDesktopDir();
    if(updated != userDesktopFolder_) {
        userDesktopFolder_ = updated;
        if(QDir(userDesktopFolder_).exists()) {
            if(enableDesktopManager_) {
                volumeSource_.configure(settings_.volumeFilter(), userDesktopFolder_);
            }
            for(DesktopWindow* win : std::as_const(desktopWindows_)) {
                win->setDesktopFolder();
            }
        }
        else {
            if(enableDesktopManager_) {
                volumeSource_.cleanupAll();
            }
            qWarning("noctalia-desktop: desktop directory does not exist: %s", qPrintable(userDesktopFolder_));
        }
    }
}

void Application::onAboutToQuit() {
    // Save icon coordinates BEFORE removing transient volume shortcuts so volume positions survive restarts.
    for(DesktopWindow* win : std::as_const(desktopWindows_)) {
        win->saveItemPositions();
    }
    screenAssignments_.save();
    volumeSource_.cleanupAll();
    // Avoid persisting transient CLI --layer override unless the user explicitly saved preferences.
    if(cliLayerOverride_.has_value()) {
        Settings diskCopy;
        diskCopy.load(profileName_);
        const SurfaceLayer savedLayer = diskCopy.surfaceLayer();
        settings_.setSurfaceLayer(savedLayer);
    }
    settings_.save();
}

void Application::syncNoctaliaServices(bool syncVolumes) {
    const bool watchWidgets = settings_.avoidNoctaliaWidgets() || settings_.passthroughWidgetInput();
    widgetTracker_.setEnabled(watchWidgets);
    if(syncVolumes) {
        volumeSource_.configure(settings_.volumeFilter(), XdgDir::readDesktopDir());
    }
}

const QHash<QString, QKeySequence>& Application::defaultShortcuts() const {
    if(defaultShortcuts_.isEmpty()) {
        defaultShortcuts_.insert(QStringLiteral("actionOpen"), QKeySequence(Qt::CTRL | Qt::Key_O));
        defaultShortcuts_.insert(QStringLiteral("actionCut"), QKeySequence::Cut);
        defaultShortcuts_.insert(QStringLiteral("actionCopy"), QKeySequence::Copy);
        defaultShortcuts_.insert(QStringLiteral("actionCopyFullPath"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C));
        defaultShortcuts_.insert(QStringLiteral("actionPaste"), QKeySequence::Paste);
        defaultShortcuts_.insert(QStringLiteral("actionSelectAll"), QKeySequence::SelectAll);
        defaultShortcuts_.insert(QStringLiteral("actionInvertSelection"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I));
        defaultShortcuts_.insert(QStringLiteral("actionDelete"), QKeySequence::Delete);
        defaultShortcuts_.insert(QStringLiteral("actionRename"), QKeySequence(Qt::Key_F2));
        defaultShortcuts_.insert(QStringLiteral("actionFileProperties"), QKeySequence(Qt::ALT | Qt::Key_Return));
        defaultShortcuts_.insert(QStringLiteral("actionCleanUp"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));
        defaultShortcuts_.insert(QStringLiteral("actionNewFolderWithSelection"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));
    }
    return defaultShortcuts_;
}

QHash<QString, QKeySequence> Application::shortcuts() const {
    QHash<QString, QKeySequence> result = defaultShortcuts();
    const auto& custom = settings_.customShortcuts();
    for(auto it = custom.constBegin(); it != custom.constEnd(); ++it) {
        if(!result.contains(it.key())) {
            continue;
        }
        result.insert(it.key(), QKeySequence(it.value(), QKeySequence::PortableText));
    }
    return result;
}

DesktopWindow* Application::createDesktopWindow(QScreen* screen, int fallbackIndex) {
    const QString name = screen ? screen->name() : QString();
    auto* window = new DesktopWindow(fallbackIndex, name);
    if(screen) {
        window->setGeometry(screen->geometry());
    }
    window->updateFromSettings(settings_, false);
    window->show();
    window->queueRelayout();
    return window;
}

void Application::desktopManager(bool enabled) {
    if(enabled == enableDesktopManager_) {
        return;
    }

    if(enabled) {
        syncNoctaliaServices(true);

        const auto allScreens = screens();
        for(QScreen* screen : allScreens) {
            connect(screen, &QScreen::geometryChanged, this, &Application::onScreenGeometryChanged);
            connect(screen, &QScreen::availableGeometryChanged, this, &Application::onAvailableGeometryChanged);
        }
        connect(this, &QGuiApplication::screenAdded, this, &Application::onScreenAdded);
        connect(this, &QGuiApplication::screenRemoved, this, &Application::onScreenRemoved);
        connect(this, &QGuiApplication::primaryScreenChanged, this, &Application::onScreenAssignmentsChanged);

        if(allScreens.isEmpty()) {
            desktopWindows_.append(createDesktopWindow(nullptr, 0));
        }
        else {
            desktopWindows_.reserve(allScreens.size());
            for(int i = 0; i < allScreens.size(); ++i) {
                desktopWindows_.append(createDesktopWindow(allScreens.at(i), i));
            }
        }
    }
    else {
        for(DesktopWindow* win : std::as_const(desktopWindows_)) {
            win->saveItemPositions();
            delete win;
        }
        desktopWindows_.clear();
        screenAssignments_.save();
        volumeSource_.cleanupAll();

        const auto allScreens = screens();
        for(QScreen* screen : allScreens) {
            disconnect(screen, &QScreen::geometryChanged, this, &Application::onScreenGeometryChanged);
            disconnect(screen, &QScreen::availableGeometryChanged, this, &Application::onAvailableGeometryChanged);
        }
        disconnect(this, &QGuiApplication::screenAdded, this, &Application::onScreenAdded);
        disconnect(this, &QGuiApplication::screenRemoved, this, &Application::onScreenRemoved);
        disconnect(this, &QGuiApplication::primaryScreenChanged, this, &Application::onScreenAssignmentsChanged);
    }

    enableDesktopManager_ = enabled;

    if(underWayland_ && !daemonMode_) {
        // Keep the process alive across temporary compositor output detach/reattach cycles.
        setQuitOnLastWindowClosed(!enableDesktopManager_);
    }
}

QList<DesktopWindow*> Application::targetWindowsForScreen(const QString& screenName) const {
    if(screenName.trimmed().isEmpty()) {
        return desktopWindows_;
    }
    QList<DesktopWindow*> matches;
    for(DesktopWindow* win : desktopWindows_) {
        if(win->screenName() == screenName) {
            matches.append(win);
        }
    }
    return matches;
}

void Application::setDesktopItemsVisible(const QString& screenName, bool visible) {
    const auto targets = targetWindowsForScreen(screenName);
    for(DesktopWindow* win : targets) {
        win->setItemsHidden(!visible);
    }
}

void Application::toggleDesktopItems(const QString& screenName) {
    const auto targets = targetWindowsForScreen(screenName);
    for(DesktopWindow* win : targets) {
        win->toggleItemsHidden();
    }
}

void Application::cleanUp(const QString& screenName) {
    const auto targets = targetWindowsForScreen(screenName);
    for(DesktopWindow* win : targets) {
        win->cleanUpIcons();
    }
}

void Application::cleanUpBy(const QString& screenName, const QString& criterion) {
    const auto parsed = StackClassifier::cleanUpCriterionFromString(criterion);
    if(!parsed.has_value()) {
        qWarning("noctalia-desktop: unknown cleanUpBy criterion: %s", qPrintable(criterion));
        return;
    }
    const auto targets = targetWindowsForScreen(screenName);
    for(DesktopWindow* win : targets) {
        win->cleanUpIconsBy(*parsed);
    }
}

void Application::setStacksEnabled(bool enabled) {
    if(settings_.useStacks() == enabled) {
        return;
    }
    settings_.setUseStacks(enabled);
    settings_.save();
    updateDesktopsFromSettings(false);
}

void Application::toggleStacks() {
    setStacksEnabled(!settings_.useStacks());
}

void Application::setStackGroupBy(const QString& groupBy) {
    const StackGroupBy parsed = StackClassifier::stackGroupByFromString(groupBy);
    if(settings_.stackGroupBy() == parsed) {
        return;
    }
    settings_.setStackGroupBy(parsed);
    settings_.save();
    updateDesktopsFromSettings(false);
}

void Application::setExclusionRects(const QString& screenName, const QString& rectsSpec) {
    const QVector<QRect> parsed = WidgetLayoutParser::parseExclusionRectsSpec(rectsSpec);
    widgetTracker_.setManualExclusionRects(screenName, parsed);
}

void Application::setMultiScreenMode(const QString& mode) {
    const MultiScreenPolicy parsed = ScreenAssignmentResolver::policyFromString(mode);
    if(settings_.multiScreenPolicy() == parsed) {
        return;
    }
    settings_.setMultiScreenPolicy(parsed);
    settings_.save();
    updateDesktopsFromSettings(false);
}

void Application::moveItemsToScreen(const QStringList& fileNames, const QString& screenName) {
    if(fileNames.isEmpty()) {
        return;
    }
    screenAssignments_.assignFiles(fileNames, screenName);
}

QStringList Application::connectedScreenNames() const {
    QStringList names;
    const auto allScreens = screens();
    for(QScreen* scr : allScreens) {
        if(scr && !scr->name().isEmpty() && !names.contains(scr->name())) {
            names.append(scr->name());
        }
    }
    if(names.isEmpty()) {
        for(DesktopWindow* win : desktopWindows_) {
            if(win && !win->screenName().isEmpty() && !names.contains(win->screenName())) {
                names.append(win->screenName());
            }
        }
    }
    return names;
}

QString Application::primaryScreenName() const {
    if(QScreen* primary = primaryScreen(); primary && !primary->name().isEmpty()) {
        return primary->name();
    }
    const QStringList names = connectedScreenNames();
    return names.isEmpty() ? QString() : names.constFirst();
}

DesktopWindow* Application::desktopWindowForView(QObject* viewObj) const {
    if(!viewObj) {
        return nullptr;
    }
    for(DesktopWindow* win : desktopWindows_) {
        if(!win) {
            continue;
        }
        if(QAbstractItemView* view = win->childView()) {
            if(viewObj == view || viewObj == view->viewport()) {
                return win;
            }
        }
    }
    return nullptr;
}

void Application::notifyFileTagsChanged(const QStringList& fileNames) {
    for(DesktopWindow* win : std::as_const(desktopWindows_)) {
        win->refreshTagsForFiles(fileNames);
    }
}

void Application::reload() {
    settings_.load(profileName_);
    screenAssignments_.load(profileName_);
    themeManager_.configure(settings_);
    if(proxyStyle_) {
        const DesktopTheme& t = themeManager_.theme();
        proxyStyle_->setRubberBandColors(t.rubberBandFill, t.rubberBandBorder);
    }
    if(cliLayerOverride_.has_value()) {
        settings_.setSurfaceLayer(*cliLayerOverride_);
    }
    updateDesktopsFromSettings(false);
}

void Application::openPreferences(const QString& page) {
    if(!desktopPreferencesDialog_) {
        desktopPreferencesDialog_ = new DesktopPreferencesDialog();
        desktopPreferencesDialog_->setEditDesktopFolder(true);
    }
    cliLayerOverride_.reset();
    desktopPreferencesDialog_->selectPage(page);
    desktopPreferencesDialog_->show();
    desktopPreferencesDialog_->raise();
    desktopPreferencesDialog_->activateWindow();
}

void Application::onThemeChanged(const DesktopTheme& theme) {
    if(proxyStyle_) {
        proxyStyle_->setRubberBandColors(theme.rubberBandFill, theme.rubberBandBorder);
    }
    for(DesktopWindow* win : std::as_const(desktopWindows_)) {
        win->applyTheme(theme);
    }
}

void Application::onNoctaliaWidgetsChanged() {
    for(DesktopWindow* win : std::as_const(desktopWindows_)) {
        win->refreshNoctaliaWidgets();
    }
}

void Application::onVolumesChanged() {
    for(DesktopWindow* win : std::as_const(desktopWindows_)) {
        win->queueRelayout(100);
    }
}

void Application::onScreenAssignmentsChanged() {
    for(DesktopWindow* win : std::as_const(desktopWindows_)) {
        win->refreshScreenOwnership();
    }
}

bool Application::event(QEvent* event) {
    const bool handled = QApplication::event(event);
    if(isPrimaryInstance_ && event && event->type() == QEvent::ApplicationPaletteChange) {
        themeManager_.refresh();
    }
    return handled;
}

void Application::updateDesktopsFromSettings(bool allowShortcutRemoval) {
    themeManager_.configure(settings_);
    if(proxyStyle_) {
        const DesktopTheme& t = themeManager_.theme();
        proxyStyle_->setRubberBandColors(t.rubberBandFill, t.rubberBandBorder);
    }
    syncNoctaliaServices(enableDesktopManager_);
    for(int i = 0; i < desktopWindows_.size(); ++i) {
        desktopWindows_.at(i)->updateFromSettings(settings_, allowShortcutRemoval && i == 0);
    }
}

void Application::openFolderInTerminal(const Fm::FilePath& path) {
    QString terminalCmd = settings_.terminal();
    if(terminalCmd.isEmpty()) {
        terminalCmd = detectFallbackTerminal();
    }
    if(terminalCmd.isEmpty()) {
        QMessageBox::warning(
            nullptr,
            tr("Terminal Not Configured"),
            tr("No terminal emulator is configured or detected. Set one in Desktop Preferences."));
        openPreferences(QStringLiteral("advanced"));
        return;
    }

    Fm::GErrorPtr err;
    const QByteArray termUtf8 = terminalCmd.toUtf8();
    if(!Fm::launchTerminal(termUtf8.constData(), path, err)) {
        QMessageBox::critical(nullptr, tr("Error"), err.message());
    }
}

void Application::openDesktopInFileManager(QWindow* sourceWindow) {
    const QString desktopDir = XdgDir::readDesktopDir();
    const QString uri = QUrl::fromLocalFile(desktopDir).toString();
    FolderLaunchOptions opts;
    opts.fileManagerOverride = settings_.fileManager();
    opts.sourceWindow = sourceWindow;
    ExternalLauncher::openUrisExternally({uri}, opts);
}

void Application::onScreenAdded(QScreen* newScreen) {
    if(!enableDesktopManager_ || !newScreen) {
        return;
    }
    connect(newScreen, &QScreen::geometryChanged, this, &Application::onScreenGeometryChanged);
    connect(newScreen, &QScreen::availableGeometryChanged, this, &Application::onAvailableGeometryChanged);

    // Replace placeholder window created when no screen existed at startup.
    if(desktopWindows_.size() == 1 && desktopWindows_.at(0)->screenName().isEmpty()) {
        DesktopWindow* placeholder = desktopWindows_.takeAt(0);
        placeholder->saveItemPositions();
        delete placeholder;
    }

    // Avoid duplicate windows for the same output name.
    for(DesktopWindow* win : std::as_const(desktopWindows_)) {
        if(!newScreen->name().isEmpty() && win->screenName() == newScreen->name()) {
            win->queueRelayout();
            return;
        }
    }

    desktopWindows_.append(createDesktopWindow(newScreen, desktopWindows_.size()));
    onScreenAssignmentsChanged();
}

void Application::onScreenRemoved(QScreen* oldScreen) {
    if(!enableDesktopManager_ || !oldScreen) {
        return;
    }
    disconnect(oldScreen, &QScreen::geometryChanged, this, &Application::onScreenGeometryChanged);
    disconnect(oldScreen, &QScreen::availableGeometryChanged, this, &Application::onAvailableGeometryChanged);

    for(int i = desktopWindows_.size() - 1; i >= 0; --i) {
        DesktopWindow* win = desktopWindows_.at(i);
        QScreen* desktopScr = win->getDesktopScreen();
        if(desktopScr == oldScreen || (!oldScreen->name().isEmpty() && win->screenName() == oldScreen->name())) {
            desktopWindows_.removeAt(i);
            win->saveItemPositions();
            delete win;
        }
    }
    onScreenAssignmentsChanged();
}

void Application::onScreenGeometryChanged(const QRect& /*rect*/) {
    if(!enableDesktopManager_) {
        return;
    }
    for(DesktopWindow* win : std::as_const(desktopWindows_)) {
        if(!underWayland_) {
            if(QScreen* scr = win->getDesktopScreen()) {
                win->setGeometry(scr->geometry());
            }
        }
        win->queueRelayout(100);
    }
}

void Application::onAvailableGeometryChanged(const QRect& /*rect*/) {
    if(!enableDesktopManager_) {
        return;
    }
    for(DesktopWindow* win : std::as_const(desktopWindows_)) {
        win->queueRelayout(100);
    }
}

void Application::installSignalHandlers() {
    if(::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, g_signalFd) != 0) {
        qWarning("noctalia-desktop: failed to create signal socketpair");
        return;
    }

    auto* notifier = new QSocketNotifier(g_signalFd[1], QSocketNotifier::Read, this);
    connect(notifier, &QSocketNotifier::activated, this, &Application::onSignalNotified);

    struct sigaction sa{};
    sa.sa_handler = posixSignalHandler;
    ::sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    ::sigaction(SIGTERM, &sa, nullptr);
    ::sigaction(SIGINT, &sa, nullptr);
}

void Application::onSignalNotified() {
    if(auto* notifier = qobject_cast<QSocketNotifier*>(sender())) {
        notifier->setEnabled(false);
        char byte = 0;
        const auto n = ::read(g_signalFd[1], &byte, sizeof(byte));
        Q_UNUSED(n);
        quit();
    }
}

} // namespace NoctaliaDesktop
