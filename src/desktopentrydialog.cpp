/*
 * Copyright (C) 2020  LXQt team
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "desktopentrydialog.h"

#include "xdgdir.h"

#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QIcon>
#include <QStandardPaths>
#include <QUrl>
#include <QWhatsThis>

#include <glib.h>

namespace NoctaliaDesktop {

DesktopEntryDialog::DesktopEntryDialog(QWidget* parent, const Fm::FilePath& dirPath)
    : QDialog(parent),
      dirPath_(dirPath) {
    ui_.setupUi(this);

    if(!dirPath_.isValid() || !dirPath_.isNative()) {
        dirPath_ = Fm::FilePath::fromLocalPath(XdgDir::readDesktopDir().toUtf8().constData());
    }

    connect(ui_.typeCombo, &QComboBox::currentIndexChanged, this, &DesktopEntryDialog::onChangingType);
    connect(ui_.iconButton, &QAbstractButton::clicked, this, &DesktopEntryDialog::onClickingIconButton);
    connect(ui_.commandButton, &QAbstractButton::clicked, this, &DesktopEntryDialog::onClickingCommandButton);
    connect(ui_.buttonBox, &QDialogButtonBox::helpRequested, this, [] {
        QWhatsThis::enterWhatsThisMode();
    });

    onChangingType(0);
}

DesktopEntryDialog::~DesktopEntryDialog() = default;

void DesktopEntryDialog::onChangingType(int type) {
    if(type == 0) {
        ui_.commandLabel->setText(tr("Command:"));
        ui_.commandEdit->setWhatsThis(tr("The command to execute."));
    }
    else {
        ui_.commandLabel->setText(tr("URL:"));
        ui_.commandEdit->setWhatsThis(tr("The URL to access."));
    }
    ui_.catLabel->setVisible(type == 0);
    ui_.catEdit->setVisible(type == 0);
}

void DesktopEntryDialog::onClickingIconButton() {
    QString iconDir;
    const QString iconThemeName = QIcon::themeName();
    const QStringList iconRoots = QStandardPaths::locateAll(
        QStandardPaths::GenericDataLocation,
        QStringLiteral("icons"),
        QStandardPaths::LocateDirectory);

    for(const QString& root : iconRoots) {
        const QString themeFolder = root + QLatin1Char('/') + iconThemeName;
        if(QDir(themeFolder).exists() && QFileInfo(themeFolder).permission(QFileDevice::ReadUser)) {
            iconDir = themeFolder;
            break;
        }
    }
    if(iconDir.isEmpty()) {
        iconDir = QStandardPaths::locate(
            QStandardPaths::GenericDataLocation,
            QStringLiteral("icons"),
            QStandardPaths::LocateDirectory);
        if(iconDir.isEmpty()) {
            return;
        }
    }

    const QString iconPath = QFileDialog::getOpenFileName(
        this,
        tr("Select an icon"),
        iconDir,
        tr("Images (*.png *.xpm *.svg *.svgz)"));
    if(iconPath.isEmpty()) {
        return;
    }

    if(iconPath.startsWith(iconDir)) {
        const QFileInfo fi(iconPath);
        ui_.iconEdit->setText(fi.completeBaseName());
    }
    else {
        ui_.iconEdit->setText(iconPath);
    }
}

void DesktopEntryDialog::onClickingCommandButton() {
    const QString home = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    if(ui_.typeCombo->currentIndex() == 0) {
        const QString path = QFileDialog::getOpenFileName(this, tr("Select an executable file"), home);
        if(!path.isEmpty()) {
            ui_.commandEdit->setText(path);
        }
    }
    else {
        const QUrl url = QFileDialog::getOpenFileUrl(this, tr("Select a file"), QUrl::fromLocalFile(home));
        if(!url.isEmpty()) {
            ui_.commandEdit->setText(url.toString());
        }
    }
}

void DesktopEntryDialog::accept() {
    QString name = ui_.nameEdit->text().trimmed();
    if(name.isEmpty()) {
        name = QStringLiteral("launcher");
    }

    GKeyFile* kf = g_key_file_new();
    g_key_file_set_string(kf, "Desktop Entry", "Name", name.toUtf8().constData());
    g_key_file_set_string(kf, "Desktop Entry", "GenericName", ui_.descriptionEdit->text().toUtf8().constData());
    g_key_file_set_string(kf, "Desktop Entry", "Comment", ui_.commentEdit->text().toUtf8().constData());

    if(ui_.typeCombo->currentIndex() == 0) {
        g_key_file_set_string(kf, "Desktop Entry", "Type", "Application");
        g_key_file_set_string(kf, "Desktop Entry", "Exec", ui_.commandEdit->text().toUtf8().constData());

        QString categories = ui_.catEdit->text().trimmed();
        if(!categories.isEmpty()) {
            if(!categories.endsWith(QLatin1Char(';'))) {
                categories.append(QLatin1Char(';'));
            }
            g_key_file_set_string(kf, "Desktop Entry", "Categories", categories.toUtf8().constData());
        }
    }
    else {
        // Store all links (including trash:///, computer:///, network:///) as standard XDG Link entries
        // so ExternalLauncher routes them to the user's configured default file manager.
        g_key_file_set_string(kf, "Desktop Entry", "Type", "Link");
        g_key_file_set_string(kf, "Desktop Entry", "URL", ui_.commandEdit->text().trimmed().toUtf8().constData());
    }

    g_key_file_set_string(kf, "Desktop Entry", "Icon", ui_.iconEdit->text().toUtf8().constData());
    g_key_file_set_string(kf, "Desktop Entry", "Terminal", ui_.terminalCombo->currentIndex() == 0 ? "false" : "true");

    const auto localDir = dirPath_.localPath();
    const QString dirStr = localDir ? QString::fromUtf8(localDir.get()) : XdgDir::readDesktopDir();

    QString baseFile = name.simplified();
    baseFile.replace(QLatin1Char(' '), QLatin1Char('_'));
    baseFile.replace(QLatin1Char('/'), QLatin1Char('_'));

    QString suffix;
    int counter = 0;
    while(QFile::exists(dirStr + QLatin1Char('/') + baseFile + suffix + QLatin1String(".desktop"))) {
        suffix = QString::number(counter++);
    }
    const QString fileName = baseFile + suffix + QLatin1String(".desktop");

    const QByteArray targetPath = (dirStr + QLatin1Char('/') + fileName).toUtf8();
    if(g_key_file_save_to_file(kf, targetPath.constData(), nullptr)) {
        Q_EMIT desktopEntryCreated(dirPath_, fileName);
    }
    g_key_file_free(kf);

    QDialog::accept();
}

} // namespace NoctaliaDesktop
