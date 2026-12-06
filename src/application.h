/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_APPLICATION_H
#define NOCTALIA_DESKTOP_APPLICATION_H

#include "screenassignments.h"
#include "settings.h"
#include "thememanager.h"
#include "volumesource.h"
#include "widgettracker.h"

#include <QApplication>
#include <QHash>
#include <QKeySequence>
#include <QList>
#include <QPointer>
#include <QProxyStyle>
#include <QTranslator>

#include <optional>

#include <libfm-qt6/core/filepath.h>
#include <libfm-qt6/libfmqt.h>

class QFileSystemWatcher;
class QScreen;
class QWindow;

namespace NoctaliaDesktop {

class DesktopWindow;
class DesktopPreferencesDialog;

class ProxyStyle : public QProxyStyle {
    Q_OBJECT
public:
    ProxyStyle() : QProxyStyle() {}
    ~ProxyStyle() override = default;

    void setRubberBandColors(const QColor& fill, const QColor& border) {
        rubberBandFill_ = fill;
        rubberBandBorder_ = border;
    }

    int styleHint(
        StyleHint hint,
        const QStyleOption* option = nullptr,
        const QWidget* widget = nullptr,
        QStyleHintReturn* returnData = nullptr) const override;

    using QProxyStyle::polish;
    using QProxyStyle::unpolish;
    void polish(QWidget* widget) override;
    void unpolish(QWidget* widget) override;
    void drawPrimitive(
        PrimitiveElement element,
        const QStyleOption* option,
        QPainter* painter,
        const QWidget* widget = nullptr) const override;
    void drawControl(
        ControlElement element,
        const QStyleOption* option,
        QPainter* painter,
        const QWidget* widget = nullptr) const override;

private:
    QColor rubberBandFill_ = QColor(0x50, 0x58, 0xb1, 56);
    QColor rubberBandBorder_ = QColor(0x50, 0x58, 0xb1, 220);
};

class Application : public QApplication {
    Q_OBJECT
    Q_PROPERTY(bool desktopManagerEnabled READ desktopManagerEnabled)

public:
    Application(int& argc, char** argv);
    ~Application() override;

    void init();
    int exec();

    Settings& settings() { return settings_; }
    const Settings& settings() const { return settings_; }
    ThemeManager& themeManager() { return themeManager_; }
    const ThemeManager& themeManager() const { return themeManager_; }
    const DesktopTheme& theme() const { return themeManager_.theme(); }
    WidgetTracker& widgetTracker() { return widgetTracker_; }
    const WidgetTracker& widgetTracker() const { return widgetTracker_; }
    VolumeSource& volumeSource() { return volumeSource_; }
    const VolumeSource& volumeSource() const { return volumeSource_; }
    ScreenAssignmentStore& screenAssignments() { return screenAssignments_; }
    const ScreenAssignmentStore& screenAssignments() const { return screenAssignments_; }
    Fm::LibFmQt& libFm() { return libFm_; }

    QStringList connectedScreenNames() const;
    QString primaryScreenName() const;
    DesktopWindow* desktopWindowForView(QObject* viewObj) const;
    void notifyFileTagsChanged(const QStringList& fileNames);

    bool underWayland() const { return underWayland_; }
    QString profileName() const { return profileName_; }

    const QHash<QString, QKeySequence>& defaultShortcuts() const;
    QHash<QString, QKeySequence> shortcuts() const;

    // Methods exported over DBus (org.noctalia.Desktop at /Desktop)
    void desktopManager(bool enabled);
    void setDesktopItemsVisible(const QString& screenName, bool visible);
    void toggleDesktopItems(const QString& screenName);
    void cleanUp(const QString& screenName);
    void cleanUpBy(const QString& screenName, const QString& criterion);
    void setStacksEnabled(bool enabled);
    void toggleStacks();
    void setStackGroupBy(const QString& groupBy);
    void setExclusionRects(const QString& screenName, const QString& rectsSpec);
    void setMultiScreenMode(const QString& mode);
    void moveItemsToScreen(const QStringList& fileNames, const QString& screenName);
    void reload();
    void openPreferences(const QString& page = QString());

    bool desktopManagerEnabled() const { return enableDesktopManager_; }

    void updateDesktopsFromSettings(bool allowShortcutRemoval = false);
    void openFolderInTerminal(const Fm::FilePath& path);
    void openDesktopInFileManager(QWindow* sourceWindow = nullptr);

protected Q_SLOTS:
    void onAboutToQuit();
    void onSignalNotified();
    void onThemeChanged(const NoctaliaDesktop::DesktopTheme& theme);
    void onNoctaliaWidgetsChanged();
    void onVolumesChanged();
    void onScreenAssignmentsChanged();
    void onScreenGeometryChanged(const QRect& rect);
    void onAvailableGeometryChanged(const QRect& rect);
    void onScreenAdded(QScreen* newScreen);
    void onScreenRemoved(QScreen* oldScreen);
    void onUserDirsChanged();

protected:
    bool event(QEvent* event) override;

private:
    bool parseCommandLineArgs();
    void registerDBusService();
    void initUserDirsWatch();
    void installSignalHandlers();
    void syncNoctaliaServices(bool syncVolumes);
    DesktopWindow* createDesktopWindow(QScreen* screen, int fallbackIndex);
    QList<DesktopWindow*> targetWindowsForScreen(const QString& screenName) const;

    bool isPrimaryInstance_;
    bool dbusRegistered_;
    Fm::LibFmQt libFm_;
    Settings settings_;
    ThemeManager themeManager_;
    WidgetTracker widgetTracker_;
    VolumeSource volumeSource_;
    ScreenAssignmentStore screenAssignments_;
    ProxyStyle* proxyStyle_;
    mutable QHash<QString, QKeySequence> defaultShortcuts_;
    QString profileName_;
    bool daemonMode_;
    bool enableDesktopManager_;
    bool underWayland_;
    std::optional<SurfaceLayer> cliLayerOverride_;

    QList<DesktopWindow*> desktopWindows_;
    QPointer<DesktopPreferencesDialog> desktopPreferencesDialog_;
    QTranslator translator_;
    QTranslator qtTranslator_;

    QFileSystemWatcher* userDirsWatcher_;
    QString userDirsFile_;
    QString userDesktopFolder_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_APPLICATION_H
