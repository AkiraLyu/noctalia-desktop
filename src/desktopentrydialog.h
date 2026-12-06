/*
 * Copyright (C) 2020  LXQt team
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_DESKTOPENTRYDIALOG_H
#define NOCTALIA_DESKTOP_DESKTOPENTRYDIALOG_H

#include "ui_desktopentrydialog.h"

#include <QDialog>
#include <libfm-qt6/core/filepath.h>

namespace NoctaliaDesktop {

class DesktopEntryDialog : public QDialog {
    Q_OBJECT
public:
    explicit DesktopEntryDialog(QWidget* parent = nullptr, const Fm::FilePath& dirPath = Fm::FilePath());
    ~DesktopEntryDialog() override;

    void accept() override;

Q_SIGNALS:
    void desktopEntryCreated(const Fm::FilePath& parent, const QString& name);

private Q_SLOTS:
    void onChangingType(int type);
    void onClickingIconButton();
    void onClickingCommandButton();

private:
    Ui::DesktopEntryDialog ui_;
    Fm::FilePath dirPath_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_DESKTOPENTRYDIALOG_H
