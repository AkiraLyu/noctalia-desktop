/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_QUICKLOOKDIALOG_H
#define NOCTALIA_DESKTOP_QUICKLOOKDIALOG_H

#include "thememanager.h"

#include <QDialog>
#include <QPixmap>
#include <QString>

#include <functional>
#include <memory>

#include <libfm-qt6/core/fileinfo.h>

class QLabel;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;

namespace NoctaliaDesktop {

// Lightweight macOS-style Quick Look preview window used when no external
// Quick Look helper (such as sushi or a custom command) is configured.
class QuickLookDialog : public QDialog {
    Q_OBJECT
public:
    using OpenCallback = std::function<void(const std::shared_ptr<const Fm::FileInfo>&)>;

    explicit QuickLookDialog(QWidget* parent = nullptr);
    ~QuickLookDialog() override;

    void setOpenCallback(OpenCallback cb);
    void applyTheme(const DesktopTheme& theme);
    void showFile(const std::shared_ptr<const Fm::FileInfo>& fileInfo, bool activate = true);

    QString currentPath() const { return currentPath_; }

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void updateScaledImage();
    void populateImagePreview(const QString& localPath);
    void populateTextPreview(const QString& localPath, qint64 fileSize);
    void populateSummaryPreview(const std::shared_ptr<const Fm::FileInfo>& fileInfo, const QString& localPath);

    std::shared_ptr<const Fm::FileInfo> currentFile_;
    QString currentPath_;
    OpenCallback openCallback_;
    DesktopTheme theme_;

    QLabel* titleLabel_;
    QLabel* subtitleLabel_;
    QPushButton* openButton_;
    QPushButton* closeButton_;
    QStackedWidget* stack_;

    QLabel* imageLabel_;
    QPixmap sourcePixmap_;

    QPlainTextEdit* textView_;

    QLabel* summaryIconLabel_;
    QLabel* summaryMetaLabel_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_QUICKLOOKDIALOG_H
