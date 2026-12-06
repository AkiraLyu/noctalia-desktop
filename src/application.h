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

#include "settings.h"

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

namespace NoctaliaDesktop {

class DesktopWindow;
class DesktopPreferencesDialog;

class ProxyStyle : public QProxyStyle {
    Q_OBJECT
public:
    ProxyStyle() : QProxyStyle() {}
    ~ProxyStyle() override = default;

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
    Fm::LibFmQt& libFm() { return libFm_; }

    bool underWayland() const { return underWayland_; }
    QString profileName() const { return profileName_; }

    const QHash<QString, QKeySequence>& defaultShortcuts() const;
    QHash<QString, QKeySequence> shortcuts() const;

    // Methods exported over DBus (org.noctalia.Desktop at /Desktop)
    void desktopManager(bool enabled);
    void setDesktopItemsVisible(const QString& screenName, bool visible);
    void toggleDesktopItems(const QString& screenName);
    void cleanUp(const QString& screenName);
    void reload();
    void openPreferences(const QString& page = QString());

    bool desktopManagerEnabled() const { return enableDesktopManager_; }

    void updateDesktopsFromSettings(bool allowShortcutRemoval = false);
    void openFolderInTerminal(const Fm::FilePath& path);
    void openDesktopInFileManager();

protected Q_SLOTS:
    void onAboutToQuit();
    void onSignalNotified();
    void onScreenGeometryChanged(const QRect& rect);
    void onAvailableGeometryChanged(const QRect& rect);
    void onScreenAdded(QScreen* newScreen);
    void onScreenRemoved(QScreen* oldScreen);
    void onUserDirsChanged();

private:
    bool parseCommandLineArgs();
    void registerDBusService();
    void initUserDirsWatch();
    void installSignalHandlers();
    DesktopWindow* createDesktopWindow(QScreen* screen, int fallbackIndex);
    QList<DesktopWindow*> targetWindowsForScreen(const QString& screenName) const;

    bool isPrimaryInstance_;
    bool dbusRegistered_;
    Fm::LibFmQt libFm_;
    Settings settings_;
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
