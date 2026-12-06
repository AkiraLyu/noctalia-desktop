/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "quicklookdialog.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMimeDatabase>
#include <QMimeType>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace NoctaliaDesktop {

namespace {

constexpr qint64 kMaxTextPreviewBytes = 128 * 1024;
constexpr int kMaxImageDimension = 2048;

bool isTextLikeMime(const QMimeType& mime) {
    if(mime.inherits(QStringLiteral("text/plain"))) {
        return true;
    }
    const QString name = mime.name();
    return name == QLatin1String("application/json")
           || name == QLatin1String("application/xml")
           || name == QLatin1String("application/javascript")
           || name == QLatin1String("application/x-shellscript")
           || name == QLatin1String("application/x-desktop")
           || name == QLatin1String("application/toml")
           || name == QLatin1String("application/x-yaml")
           || name.endsWith(QLatin1String("+json"))
           || name.endsWith(QLatin1String("+xml"));
}

bool isPreviewableImage(const QString& localPath) {
    QImageReader reader(localPath);
    reader.setDecideFormatFromContent(true);
    return reader.canRead();
}

} // namespace

QuickLookDialog::QuickLookDialog(QWidget* parent)
    : QDialog(parent, Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint),
      currentFile_(),
      currentPath_(),
      openCallback_(),
      theme_(),
      titleLabel_(new QLabel(this)),
      subtitleLabel_(new QLabel(this)),
      openButton_(new QPushButton(tr("Open"), this)),
      closeButton_(new QPushButton(tr("Close"), this)),
      stack_(new QStackedWidget(this)),
      imageLabel_(new QLabel(this)),
      sourcePixmap_(),
      textView_(new QPlainTextEdit(this)),
      summaryIconLabel_(new QLabel(this)),
      summaryMetaLabel_(new QLabel(this)) {

    setObjectName(QStringLiteral("QuickLookDialog"));
    setWindowTitle(tr("Quick Look"));
    setMinimumSize(460, 340);
    resize(680, 500);

    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(16, 14, 16, 14);
    rootLayout->setSpacing(10);

    // Header bar
    auto* headerLayout = new QHBoxLayout();
    headerLayout->setSpacing(10);

    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    QFont titleFont = titleLabel_->font();
    titleFont.setBold(true);
    titleFont.setPointSizeF(titleFont.pointSizeF() + 1.5);
    titleLabel_->setFont(titleFont);
    titleLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    QFont subFont = subtitleLabel_->font();
    subFont.setPointSizeF(std::max(8.0, subFont.pointSizeF() - 1.0));
    subtitleLabel_->setFont(subFont);
    subtitleLabel_->setObjectName(QStringLiteral("quickLookSubtitle"));

    titleCol->addWidget(titleLabel_);
    titleCol->addWidget(subtitleLabel_);

    openButton_->setDefault(false);
    openButton_->setAutoDefault(false);
    openButton_->setIcon(QIcon::fromTheme(QStringLiteral("document-open")));
    connect(openButton_, &QPushButton::clicked, this, [this] {
        if(openCallback_ && currentFile_) {
            openCallback_(currentFile_);
        }
        hide();
    });

    closeButton_->setDefault(false);
    closeButton_->setAutoDefault(false);
    connect(closeButton_, &QPushButton::clicked, this, &QDialog::hide);

    headerLayout->addLayout(titleCol, 1);
    headerLayout->addWidget(openButton_);
    headerLayout->addWidget(closeButton_);
    rootLayout->addLayout(headerLayout);

    auto* divider = new QFrame(this);
    divider->setFrameShape(QFrame::HLine);
    divider->setObjectName(QStringLiteral("quickLookDivider"));
    rootLayout->addWidget(divider);

    // Page 0: Image preview
    imageLabel_->setAlignment(Qt::AlignCenter);
    imageLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    stack_->addWidget(imageLabel_);

    // Page 1: Text / source preview
    textView_->setReadOnly(true);
    textView_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    textView_->setLineWrapMode(QPlainTextEdit::NoWrap);
    textView_->setObjectName(QStringLiteral("quickLookText"));
    stack_->addWidget(textView_);

    // Page 2: Metadata / icon summary (folders, PDFs, binaries, archives)
    auto* summaryPage = new QWidget(this);
    auto* summaryLayout = new QVBoxLayout(summaryPage);
    summaryLayout->setAlignment(Qt::AlignCenter);
    summaryLayout->setSpacing(14);
    summaryIconLabel_->setAlignment(Qt::AlignCenter);
    summaryMetaLabel_->setAlignment(Qt::AlignCenter);
    summaryMetaLabel_->setWordWrap(true);
    summaryMetaLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    summaryLayout->addWidget(summaryIconLabel_);
    summaryLayout->addWidget(summaryMetaLabel_);
    stack_->addWidget(summaryPage);

    rootLayout->addWidget(stack_, 1);
    applyTheme(theme_);
}

QuickLookDialog::~QuickLookDialog() = default;

void QuickLookDialog::setOpenCallback(OpenCallback cb) {
    openCallback_ = std::move(cb);
}

void QuickLookDialog::applyTheme(const DesktopTheme& theme) {
    theme_ = theme;
    QColor subColor = theme.onSurfaceColor;
    subColor.setAlpha(170);

    const QString bg = theme.surfaceColor.name(QColor::HexRgb);
    const QString fg = theme.onSurfaceColor.name(QColor::HexRgb);
    const QString sub = subColor.name(QColor::HexArgb);
    const QString accent = theme.accentColor.name(QColor::HexRgb);
    const QString onAccent = theme.onAccentColor.name(QColor::HexRgb);
    const QString outline = theme.outlineColor.name(QColor::HexArgb);
    const QString textBg = theme.isDark ? QStringLiteral("#15161e") : QStringLiteral("#ffffff");

    setStyleSheet(QStringLiteral(
        "QDialog#QuickLookDialog { background-color: %1; color: %2; }"
        "QLabel { color: %2; background: transparent; }"
        "QLabel#quickLookSubtitle { color: %3; }"
        "QFrame#quickLookDivider { color: %6; background-color: %6; max-height: 1px; border: none; }"
        "QPlainTextEdit#quickLookText {"
        "  background-color: %7;"
        "  color: %2;"
        "  border: 1px solid %6;"
        "  border-radius: 8px;"
        "  padding: 8px;"
        "}"
        "QPushButton {"
        "  padding: 5px 12px;"
        "  border-radius: 6px;"
        "  border: 1px solid %6;"
        "  background-color: transparent;"
        "  color: %2;"
        "}"
        "QPushButton:hover { background-color: %4; color: %5; border-color: %4; }")
                      .arg(bg, fg, sub, accent, onAccent, outline, textBg));
}

void QuickLookDialog::showFile(const std::shared_ptr<const Fm::FileInfo>& fileInfo, bool activate) {
    if(!fileInfo) {
        return;
    }
    currentFile_ = fileInfo;
    sourcePixmap_ = QPixmap();

    const auto local = fileInfo->path().localPath();
    const QString localPath = local ? QString::fromUtf8(local.get()) : QString();
    currentPath_ = !localPath.isEmpty()
                       ? localPath
                       : QString::fromUtf8(fileInfo->path().toString().get());

    const QString displayName = fileInfo->displayName();
    titleLabel_->setText(displayName);
    setWindowTitle(displayName + QStringLiteral(" — ") + tr("Quick Look"));

    const QLocale loc;
    const QFileInfo fi(localPath);
    const QMimeDatabase mimeDb;
    const QMimeType mime = (!localPath.isEmpty() && fi.exists())
                               ? mimeDb.mimeTypeForFile(localPath)
                               : QMimeType();

    QStringList metaParts;
    if(mime.isValid() && !mime.comment().isEmpty()) {
        metaParts << mime.comment();
    }
    else if(fileInfo->isDir()) {
        metaParts << tr("Folder");
    }
    if(fi.exists() && fi.isFile()) {
        metaParts << loc.formattedDataSize(fi.size());
    }
    if(fi.exists()) {
        metaParts << loc.toString(fi.lastModified(), QLocale::ShortFormat);
    }
    subtitleLabel_->setText(metaParts.join(QStringLiteral("  ·  ")));

    if(!localPath.isEmpty() && fi.exists() && fi.isFile()) {
        if(isPreviewableImage(localPath)) {
            populateImagePreview(localPath);
        }
        else if(mime.isValid() && isTextLikeMime(mime)) {
            populateTextPreview(localPath, fi.size());
        }
        else {
            populateSummaryPreview(fileInfo, localPath);
        }
    }
    else {
        populateSummaryPreview(fileInfo, localPath);
    }

    if(!isVisible()) {
        show();
    }
    if(activate) {
        raise();
        activateWindow();
    }
}

void QuickLookDialog::populateImagePreview(const QString& localPath) {
    QImageReader reader(localPath);
    reader.setAutoTransform(true);
    reader.setDecideFormatFromContent(true);
    const QSize origSize = reader.size();
    if(origSize.isValid() && (origSize.width() > kMaxImageDimension || origSize.height() > kMaxImageDimension)) {
        reader.setScaledSize(origSize.scaled(kMaxImageDimension, kMaxImageDimension, Qt::KeepAspectRatio));
    }

    const QImage image = reader.read();
    if(image.isNull()) {
        populateSummaryPreview(currentFile_, localPath);
        return;
    }

    if(origSize.isValid()) {
        subtitleLabel_->setText(
            QStringLiteral("%1 × %2  ·  %3")
                .arg(origSize.width())
                .arg(origSize.height())
                .arg(subtitleLabel_->text()));
    }
    sourcePixmap_ = QPixmap::fromImage(image);
    stack_->setCurrentIndex(0);
    updateScaledImage();
}

void QuickLookDialog::populateTextPreview(const QString& localPath, qint64 fileSize) {
    QFile file(localPath);
    if(!file.open(QIODevice::ReadOnly)) {
        populateSummaryPreview(currentFile_, localPath);
        return;
    }
    const QByteArray bytes = file.read(kMaxTextPreviewBytes);
    QString text = QString::fromUtf8(bytes);
    if(fileSize > kMaxTextPreviewBytes) {
        text.append(QStringLiteral("\n\n")
                    + tr("— Preview truncated at %1 —")
                          .arg(QLocale().formattedDataSize(kMaxTextPreviewBytes)));
    }
    textView_->setPlainText(text);
    textView_->moveCursor(QTextCursor::Start);
    stack_->setCurrentIndex(1);
}

void QuickLookDialog::populateSummaryPreview(
    const std::shared_ptr<const Fm::FileInfo>& fileInfo,
    const QString& localPath) {
    QIcon icon;
    if(fileInfo && fileInfo->icon()) {
        icon = fileInfo->icon()->qicon();
    }
    if(icon.isNull()) {
        icon = QIcon::fromTheme(fileInfo && fileInfo->isDir()
                                    ? QStringLiteral("folder")
                                    : QStringLiteral("text-x-generic"));
    }
    summaryIconLabel_->setPixmap(icon.pixmap(QSize(128, 128), devicePixelRatioF()));

    QStringList lines;
    const QFileInfo fi(localPath);
    if(!localPath.isEmpty() && fi.isDir()) {
        const QDir dir(localPath);
        const auto count = dir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).size();
        lines << tr("Items: %n", nullptr, static_cast<int>(count));
    }
    if(fileInfo && fileInfo->isSymlink() && !fileInfo->target().empty()) {
        lines << tr("Target: %1").arg(QString::fromStdString(fileInfo->target()));
    }
    if(!currentPath_.isEmpty()) {
        lines << tr("Location: %1").arg(currentPath_);
    }
    if(fi.exists()) {
        lines << tr("Modified: %1").arg(QLocale().toString(fi.lastModified(), QLocale::LongFormat));
    }
    lines << tr("Press Space or Esc to close, Ctrl+O or Enter to open.");
    summaryMetaLabel_->setText(lines.join(QLatin1Char('\n')));
    stack_->setCurrentIndex(2);
}

void QuickLookDialog::updateScaledImage() {
    if(sourcePixmap_.isNull() || stack_->currentIndex() != 0) {
        return;
    }
    const qreal dpr = devicePixelRatioF();
    const QSize targetLogical = imageLabel_->size().boundedTo(QSize(4096, 4096));
    if(targetLogical.width() <= 4 || targetLogical.height() <= 4) {
        return;
    }
    const QSize targetPhysical = targetLogical * dpr;
    QPixmap scaled = (sourcePixmap_.width() > targetPhysical.width()
                      || sourcePixmap_.height() > targetPhysical.height())
                         ? sourcePixmap_.scaled(targetPhysical, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                         : sourcePixmap_;
    scaled.setDevicePixelRatio(dpr);
    imageLabel_->setPixmap(scaled);
}

void QuickLookDialog::keyPressEvent(QKeyEvent* event) {
    const int k = event->key();
    if(k == Qt::Key_Space || k == Qt::Key_Escape) {
        hide();
        event->accept();
        return;
    }
    if(k == Qt::Key_Return || k == Qt::Key_Enter
       || (k == Qt::Key_O && (event->modifiers() & Qt::ControlModifier))) {
        if(openCallback_ && currentFile_) {
            openCallback_(currentFile_);
        }
        hide();
        event->accept();
        return;
    }
    QDialog::keyPressEvent(event);
}

void QuickLookDialog::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    updateScaledImage();
}

} // namespace NoctaliaDesktop
