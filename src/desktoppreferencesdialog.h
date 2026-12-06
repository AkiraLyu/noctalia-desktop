/*
 * Copyright (C) 2013  Hong Jen Yee (PCMan) <pcman.tw@gmail.com>
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_DESKTOPPREFERENCESDIALOG_H
#define NOCTALIA_DESKTOP_DESKTOPPREFERENCESDIALOG_H

#include "ui_desktop-folder.h"
#include "ui_desktop-preferences.h"

#include <QDialog>
#include <QString>

namespace NoctaliaDesktop {

class DesktopPreferencesDialog : public QDialog {
    Q_OBJECT
public:
    explicit DesktopPreferencesDialog(QWidget* parent = nullptr, Qt::WindowFlags f = Qt::WindowFlags());
    ~DesktopPreferencesDialog() override;

    void accept() override;
    void selectPage(const QString& name);
    void setEditDesktopFolder(bool enabled);

protected Q_SLOTS:
    void onApplyClicked();
    void onBrowseDesktopFolderClicked();
    void onBrowsePalettePathClicked();
    void lockMargins(bool lock);
    void onArrangeModeChanged(int index);
    void updateThemeControlStates();

private:
    void setupDesktopFolderUi();
    void refreshThemeStatusLabel();
    void applySettings();

    Ui::DesktopPreferencesDialog ui_;
    Ui::DesktopFolder uiDesktopFolder_;
    bool editDesktopFolderEnabled_;
    QWidget* desktopFolderWidget_;
    QString desktopFolder_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_DESKTOPPREFERENCESDIALOG_H
