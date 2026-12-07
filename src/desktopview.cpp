/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "desktopview.h"

#include "application.h"
#include "settings.h"
#include "surface.h"

#include <QAbstractScrollArea>
#include <QAction>
#include <QCursor>
#include <QIcon>
#include <QMenu>
#include <QMessageBox>

#include <libfm-qt6/filelauncher.h>
#include <libfm-qt6/filemenu.h>
#include <libfm-qt6/foldermenu.h>
#include <libfm-qt6/proxyfoldermodel.h>

namespace NoctaliaDesktop {

DesktopView::DesktopView(QWidget* parent)
    : Fm::FolderView(Fm::FolderView::IconMode, parent) {
    DesktopSurface::prepareTransparentWidget(this, qobject_cast<QAbstractScrollArea*>(childView()));
    const Settings& settings = static_cast<Application*>(qApp)->settings();
    applyViewSettings(settings);
}

DesktopView::~DesktopView() = default;

void DesktopView::onFileClicked(int type, const std::shared_ptr<const Fm::FileInfo>& fileInfo) {
    if(type == MiddleClick) {
        if(fileInfo && fileInfo->isDir()) {
            Fm::FileInfoList files;
            files.emplace_back(fileInfo);
            launchFiles(std::move(files));
        }
        return;
    }

    if(type == ActivatedClick) {
        if(fileLauncher()) {
            auto files = selectedFiles();
            if(!files.empty()) {
                if(files.size() > 20) {
                    const QMessageBox::StandardButton answer = QMessageBox::question(
                        window(),
                        tr("Many files"),
                        tr("Do you want to open these %n file(s)?", nullptr, static_cast<int>(files.size())),
                        QMessageBox::Yes | QMessageBox::No,
                        QMessageBox::No);
                    if(answer == QMessageBox::No) {
                        return;
                    }
                }
                launchFiles(std::move(files));
            }
        }
        return;
    }

    if(type == ContextMenuClick) {
        // Show the libfm-qt menus here because FolderView runs them synchronously.
        auto files = selectedFiles();
        const auto folder = folderInfo();
        if(fileInfo && !files.empty()) {
            auto folderPath = path();
            bool isWritableDir = !folder || folder->isWritable();
            const auto& first = files.front();
            if(files.size() == 1 && first->isDir() && first->path().isValid()) {
                folderPath = first->path();
                isWritableDir = first->isWritable();
            }

            auto* menu = new Fm::FileMenu(std::move(files), fileInfo, folderPath, isWritableDir, QString(), childView());
            menu->setFileLauncher(fileLauncher());
            menu->addTrustAction();
            prepareFileMenu(menu);
            popupContextMenu(menu);
        }
        else if(folder) {
            auto* menu = new Fm::FolderMenu(this, this);
            prepareFolderMenu(menu);
            popupContextMenu(menu);
        }
    }
}

void DesktopView::popupContextMenu(QMenu* menu) {
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->popup(QCursor::pos());
}

void DesktopView::onOpenInTerminal() {
    auto* app = static_cast<Application*>(qApp);
    auto* menu = static_cast<Fm::FileMenu*>(sender()->parent());
    if(!menu) {
        return;
    }
    const auto files = menu->files();
    for(const auto& file : files) {
        if(file && file->isDir() && file->isNative()) {
            app->openFolderInTerminal(file->path());
        }
    }
}

void DesktopView::prepareFileMenu(Fm::FileMenu* menu) {
    const Settings& settings = static_cast<Application*>(qApp)->settings();
    menu->setConfirmDelete(settings.confirmDelete());
    menu->setConfirmTrash(settings.confirmTrash());
    menu->setUseTrash(settings.useTrash());

    bool allNative = true;
    bool allDirectory = true;
    const auto files = menu->files();
    for(const auto& fi : files) {
        if(!fi->isDir()) {
            allDirectory = false;
        }
        else if(!fi->isNative()) {
            allNative = false;
        }
    }

    if(allDirectory && allNative && !files.empty()) {
        auto* action = new QAction(QIcon::fromTheme(QStringLiteral("utilities-terminal")), tr("Open in Termina&l"), menu);
        connect(action, &QAction::triggered, this, &DesktopView::onOpenInTerminal);
        menu->insertAction(menu->separator1(), action);
    }
    else if(!allDirectory) {
        if(menu->pasteAction()) {
            menu->pasteAction()->setVisible(false);
        }
        if(menu->createAction()) {
            menu->createAction()->setVisible(false);
        }
    }
}

void DesktopView::addOpenFolderActions(QMenu* menu) {
    if(!menu) {
        return;
    }
    auto info = folderInfo();
    if(info && info->isNative()) {
        auto* openFmAction = new QAction(
            QIcon::fromTheme(QStringLiteral("system-file-manager")),
            tr("Open in &File Manager"),
            menu);
        connect(openFmAction, &QAction::triggered, this, [this] {
            QWindow* srcWin = window() ? window()->windowHandle() : nullptr;
            static_cast<Application*>(qApp)->openDesktopInFileManager(srcWin);
        });
        menu->addAction(openFmAction);

        auto* termAction = new QAction(
            QIcon::fromTheme(QStringLiteral("utilities-terminal")),
            tr("Open in Termina&l"),
            menu);
        connect(termAction, &QAction::triggered, this, [info] {
            static_cast<Application*>(qApp)->openFolderInTerminal(info->path());
        });
        menu->addAction(termAction);
    }
}

void DesktopView::prepareFolderMenu(Fm::FolderMenu* menu) {
    Fm::FolderView::prepareFolderMenu(menu);
}

void DesktopView::applyViewSettings(const Settings& settings) {
    const int iconSize = settings.desktopIconSize();
    setIconSize(Fm::FolderView::IconMode, QSize(iconSize, iconSize));
    setMargins(settings.desktopCellMargins());
    setAutoSelectionDelay(settings.singleClick() ? settings.autoSelectionDelay() : 0);
    setCtrlRightClick(settings.ctrlRightClick());
    setShadowHidden(settings.shadowHidden());

    if(Fm::ProxyFolderModel* proxy = model()) {
        proxy->setShowThumbnails(settings.showThumbnails());
        proxy->setBackupAsHidden(settings.backupAsHidden());
    }
}

void DesktopView::launchFiles(Fm::FileInfoList files) {
    if(fileLauncher() && !files.empty()) {
        fileLauncher()->launchFiles(nullptr, std::move(files));
    }
}

} // namespace NoctaliaDesktop
