/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_DESKTOPVIEW_H
#define NOCTALIA_DESKTOP_DESKTOPVIEW_H

#include <libfm-qt6/folderview.h>

class QMenu;

namespace Fm {
class FileMenu;
class FolderMenu;
} // namespace Fm

namespace NoctaliaDesktop {

class Settings;

class DesktopView : public Fm::FolderView {
    Q_OBJECT
public:
    explicit DesktopView(QWidget* parent = nullptr);
    ~DesktopView() override;

    void applyViewSettings(const Settings& settings);

protected Q_SLOTS:
    void onOpenInTerminal();

protected:
    void onFileClicked(int type, const std::shared_ptr<const Fm::FileInfo>& fileInfo) override;
    void prepareFileMenu(Fm::FileMenu* menu) override;
    void prepareFolderMenu(Fm::FolderMenu* menu) override;

    static void popupContextMenu(QMenu* menu);
    void addOpenFolderActions(QMenu* menu);
    void launchFiles(Fm::FileInfoList files);
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_DESKTOPVIEW_H
