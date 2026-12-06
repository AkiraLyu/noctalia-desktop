/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "desktopitemdelegate.h"

#include <QAbstractItemView>
#include <QFontMetricsF>
#include <QIcon>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QStyle>
#include <QTextCursor>
#include <QTextEdit>
#include <QTextLayout>
#include <QTextOption>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <memory>

#include <libfm-qt6/core/fileinfo.h>
#include <libfm-qt6/foldermodel.h>

namespace NoctaliaDesktop {

namespace {

constexpr qreal kIconTextGap = 5.0;
constexpr qreal kPillPadX = 6.0;
constexpr qreal kPillPadY = 1.5;
constexpr qreal kPillRadius = 5.0;

int platePadXForIcon(int iconWidth) {
    return std::clamp(static_cast<int>(std::lround(iconWidth * 0.14)), 5, 11);
}

int platePadYForIcon(int iconHeight) {
    return std::clamp(static_cast<int>(std::lround(iconHeight * 0.11)), 4, 9);
}

qreal plateRadiusForIcon(int iconWidth) {
    return std::clamp(iconWidth * 0.16, 6.0, 14.0);
}

int labelWidthForIcon(int iconWidth) {
    const int plateW = iconWidth + 2 * platePadXForIcon(iconWidth);
    return std::max(plateW + 18, static_cast<int>(std::lround(iconWidth * 1.68)));
}

bool isOpaqueThumbnailCard(const QPixmap& pixmap) {
    if(pixmap.isNull() || pixmap.width() < 24 || pixmap.height() < 24) {
        return false;
    }
    const QImage img = pixmap.toImage();
    if(!img.hasAlphaChannel()) {
        return true;
    }
    // Check the four inset corners: real document/photo thumbnails are solid rectangles,
    // whereas standard vector app/folder icons have transparent corners.
    const int w = img.width();
    const int h = img.height();
    const int inset = 1;
    const int a0 = qAlpha(img.pixel(inset, inset));
    const int a1 = qAlpha(img.pixel(w - 1 - inset, inset));
    const int a2 = qAlpha(img.pixel(inset, h - 1 - inset));
    const int a3 = qAlpha(img.pixel(w - 1 - inset, h - 1 - inset));
    return a0 > 240 && a1 > 240 && a2 > 240 && a3 > 240;
}

} // namespace

DesktopItemDelegate::DesktopItemDelegate(QAbstractItemView* view, QObject* parent)
    : Fm::FolderItemDelegate(view, parent),
      theme_(),
      maxTextLines_(2),
      showUntrustedBadge_(false),
      showSymlinkBadge_(true),
      dimHiddenFiles_(true),
      editingIndex_() {
}

DesktopItemDelegate::~DesktopItemDelegate() = default;

void DesktopItemDelegate::setTheme(const DesktopTheme& theme) {
    theme_ = theme;
    setShadowColor(theme.labelShadowColor);
}

void DesktopItemDelegate::setMaxTextLines(int lines) {
    maxTextLines_ = std::clamp(lines, 1, 4);
}

void DesktopItemDelegate::setShowUntrustedBadge(bool show) {
    showUntrustedBadge_ = show;
}

void DesktopItemDelegate::setShowSymlinkBadge(bool show) {
    showSymlinkBadge_ = show;
}

void DesktopItemDelegate::setDimHiddenFiles(bool dim) {
    dimHiddenFiles_ = dim;
    setShadowHidden(dim);
}

QSize DesktopItemDelegate::computeCellSize(const QFont& font) const {
    const QSize iconSz = iconSize().isValid() ? iconSize() : QSize(64, 64);
    const QSize margins = getMargins();
    const QFontMetricsF fm(font);

    const int plateH = iconSz.height() + 2 * platePadYForIcon(iconSz.height());
    const int textW = labelWidthForIcon(iconSz.width());
    const qreal lineH = std::ceil(fm.height());

    const int cellW = textW + 2 * margins.width() + static_cast<int>(std::ceil(2.0 * kPillPadX));
    const int cellH = margins.height()
                      + plateH
                      + static_cast<int>(std::ceil(kIconTextGap))
                      + static_cast<int>(std::ceil(maxTextLines_ * lineH + 2.0 * kPillPadY))
                      + margins.height()
                      + 2;
    return QSize(cellW, cellH);
}

DesktopItemDelegate::ItemLayout DesktopItemDelegate::computeItemLayout(
    const QRectF& cellRect,
    const QFont& font,
    const QString& text) const {

    ItemLayout layout;
    const QSize iconSz = iconSize().isValid() ? iconSize() : QSize(64, 64);
    const QSize margins = getMargins();
    const int padX = platePadXForIcon(iconSz.width());
    const int padY = platePadYForIcon(iconSz.height());
    const qreal plateW = iconSz.width() + 2 * padX;
    const qreal plateH = iconSz.height() + 2 * padY;

    layout.plateRadius = plateRadiusForIcon(iconSz.width());
    layout.iconPlateRect = QRectF(
        cellRect.left() + (cellRect.width() - plateW) * 0.5,
        cellRect.top() + margins.height(),
        plateW,
        plateH);

    layout.iconRect = QRectF(
        layout.iconPlateRect.left() + padX,
        layout.iconPlateRect.top() + padY,
        iconSz.width(),
        iconSz.height());

    const qreal maxTextW = std::max<qreal>(24.0, cellRect.width() - 2.0 * (margins.width() + kPillPadX));
    const qreal textTop = layout.iconPlateRect.bottom() + kIconTextGap;
    const QFontMetricsF fm(font);
    const qreal lineH = std::ceil(fm.height());
    layout.textAreaRect = QRectF(
        cellRect.left() + (cellRect.width() - maxTextW) * 0.5,
        textTop,
        maxTextW,
        maxTextLines_ * lineH);

    if(text.isEmpty()) {
        return layout;
    }

    QTextLayout textLayout(text, font);
    QTextOption textOpt;
    textOpt.setAlignment(Qt::AlignHCenter);
    textOpt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    textLayout.setTextOption(textOpt);

    textLayout.beginLayout();
    qreal y = textTop;
    for(int i = 0; i < maxTextLines_; ++i) {
        QTextLine line = textLayout.createLine();
        if(!line.isValid()) {
            break;
        }
        line.setLineWidth(maxTextW);
        const int start = line.textStart();
        const int len = line.textLength();
        const bool isLastAllowed = (i == maxTextLines_ - 1);
        const bool hasRemainder = (start + len < text.size());

        QString lineStr;
        if(isLastAllowed && hasRemainder) {
            const QString remaining = text.mid(start).simplified();
            // macOS Finder middle-elision keeps both the filename prefix and its extension visible.
            lineStr = fm.elidedText(remaining, Qt::ElideMiddle, maxTextW);
        }
        else {
            lineStr = text.mid(start, len).trimmed();
        }

        const qreal advanceW = std::min(maxTextW, std::ceil(fm.horizontalAdvance(lineStr)));
        const QRectF lineRect(
            cellRect.left() + (cellRect.width() - advanceW) * 0.5,
            y,
            advanceW,
            lineH);
        layout.lines.push_back(WrappedLine{lineStr, lineRect});
        layout.textUnionRect = layout.textUnionRect.isNull()
                                   ? lineRect
                                   : layout.textUnionRect.united(lineRect);
        y += lineH;
    }
    textLayout.endLayout();

    return layout;
}

QRectF DesktopItemDelegate::labelBoundingRect(
    const QRect& visualRect,
    const QFont& font,
    const QModelIndex& index) const {
    if(!index.isValid()) {
        return QRectF();
    }
    const QString text = index.data(Qt::DisplayRole).toString();
    const ItemLayout layout = computeItemLayout(QRectF(visualRect), font, text);
    if(layout.textUnionRect.isNull()) {
        return QRectF();
    }
    return layout.textUnionRect.adjusted(-kPillPadX, -kPillPadY, kPillPadX, kPillPadY);
}

bool DesktopItemDelegate::isPointOnLabel(
    const QRect& visualRect,
    const QFont& font,
    const QModelIndex& index,
    const QPoint& pos) const {
    const QRectF box = labelBoundingRect(visualRect, font, index);
    return !box.isNull() && box.contains(QPointF(pos));
}

QSize DesktopItemDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& /*index*/) const {
    if(itemSize().isValid() && !itemSize().isEmpty()) {
        return itemSize();
    }
    return computeCellSize(option.font);
}

void DesktopItemDelegate::drawSymlinkBadge(QPainter* painter, const QRectF& iconRect) const {
    const qreal badgeSz = std::clamp(iconRect.width() * 0.27, 13.0, 20.0);
    const QRectF badgeRect(
        iconRect.left() + 1.0,
        iconRect.bottom() - badgeSz - 1.0,
        badgeSz,
        badgeSz);
    const qreal r = badgeSz * 0.24;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    // Soft drop shadow
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(0, 0, 0, 85));
    painter->drawRoundedRect(badgeRect.translated(0.0, 1.0), r, r);

    // Crisp macOS alias square badge
    painter->setBrush(QColor(255, 255, 255, 240));
    painter->setPen(QPen(QColor(0, 0, 0, 48), 0.75));
    painter->drawRoundedRect(badgeRect, r, r);

    // Curved alias arrow
    const QRectF inner = badgeRect.adjusted(badgeSz * 0.22, badgeSz * 0.24, -badgeSz * 0.22, -badgeSz * 0.22);
    QPainterPath shaft;
    shaft.moveTo(inner.left() + inner.width() * 0.08, inner.bottom() - inner.height() * 0.06);
    shaft.quadTo(
        inner.left() + inner.width() * 0.14,
        inner.top() + inner.height() * 0.22,
        inner.right() - inner.width() * 0.12,
        inner.top() + inner.height() * 0.24);

    QPen arrowPen(QColor(0x22, 0x24, 0x2c), std::max<qreal>(1.5, badgeSz * 0.12), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter->setPen(arrowPen);
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(shaft);

    const qreal head = inner.width() * 0.34;
    const QPointF tip(inner.right() - inner.width() * 0.05, inner.top() + inner.height() * 0.24);
    QPainterPath headPath;
    headPath.moveTo(tip.x() - head, tip.y() - head * 0.58);
    headPath.lineTo(tip.x(), tip.y());
    headPath.lineTo(tip.x() - head * 0.85, tip.y() + head * 0.72);
    painter->drawPath(headPath);

    painter->restore();
}

void DesktopItemDelegate::drawUntrustedBadge(QPainter* painter, const QRectF& iconRect) const {
    const qreal badgeSz = std::clamp(iconRect.width() * 0.25, 13.0, 18.0);
    const QRectF badgeRect(
        iconRect.right() - badgeSz - 1.0,
        iconRect.bottom() - badgeSz - 1.0,
        badgeSz,
        badgeSz);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(QColor(255, 255, 255, 200), 1.0));
    painter->setBrush(QColor(0xd9, 0x77, 0x06, 232));
    painter->drawEllipse(badgeRect);

    QFont f = painter->font();
    f.setBold(true);
    f.setPixelSize(std::max(9, static_cast<int>(std::round(badgeSz * 0.68))));
    painter->setFont(f);
    painter->setPen(Qt::white);
    painter->drawText(badgeRect, Qt::AlignCenter, QStringLiteral("!"));
    painter->restore();
}

void DesktopItemDelegate::drawSelectedPill(
    QPainter* painter,
    const QVector<WrappedLine>& lines,
    const QColor& fillColor) const {
    if(lines.isEmpty()) {
        return;
    }

    QPainterPath merged;
    merged.setFillRule(Qt::WindingFill);
    for(int i = 0; i < lines.size(); ++i) {
        const qreal extraBottom = (i + 1 < lines.size()) ? 1.5 : 0.0;
        const QRectF pillRect = lines[i].rect.adjusted(
            -kPillPadX,
            -kPillPadY,
            kPillPadX,
            kPillPadY + extraBottom);
        QPainterPath linePath;
        linePath.addRoundedRect(pillRect, kPillRadius, kPillRadius);
        merged = (i == 0) ? linePath : merged.united(linePath);
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    // Subtle grounding shadow beneath the selected pill for contrast on bright wallpapers.
    painter->setBrush(QColor(0, 0, 0, 46));
    painter->drawPath(merged.translated(0.0, 1.0));
    painter->setBrush(fillColor);
    painter->drawPath(merged);
    painter->restore();
}

void DesktopItemDelegate::drawShadowedText(
    QPainter* painter,
    const QVector<WrappedLine>& lines,
    const QFont& font) const {
    if(lines.isEmpty()) {
        return;
    }

    painter->save();
    painter->setFont(font);
    const QColor baseShadow = theme_.labelShadowColor.isValid()
                                  ? theme_.labelShadowColor
                                  : QColor(0, 0, 0, 195);

    if(baseShadow.alpha() > 0) {
        struct ShadowPass {
            qreal dx;
            qreal dy;
            qreal alphaScale;
        };
        // Soft layered shadow approximates Gaussian drop shadow with minimal CPU cost.
        static constexpr ShadowPass kPasses[] = {
            {0.0, 1.8, 0.34},
            {-0.8, 1.0, 0.28},
            {0.8, 1.0, 0.28},
            {0.0, 1.0, 0.72},
            {0.0, 0.0, 0.22},
        };
        for(const ShadowPass& pass : kPasses) {
            QColor c = baseShadow;
            c.setAlpha(std::clamp(static_cast<int>(std::lround(baseShadow.alpha() * pass.alphaScale)), 0, 255));
            painter->setPen(c);
            for(const WrappedLine& line : lines) {
                painter->drawText(line.rect.translated(pass.dx, pass.dy), Qt::AlignCenter, line.text);
            }
        }
    }

    painter->setPen(theme_.labelColor);
    for(const WrappedLine& line : lines) {
        painter->drawText(line.rect, Qt::AlignCenter, line.text);
    }
    painter->restore();
}

void DesktopItemDelegate::paint(
    QPainter* painter,
    const QStyleOptionViewItem& option,
    const QModelIndex& index) const {

    if(!index.isValid() || !painter) {
        return;
    }

    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);

    const auto fileData = index.data(Fm::FolderModel::FileInfoRole);
    const auto fileInfo = fileData.value<std::shared_ptr<const Fm::FileInfo>>();
    const bool isHidden = (fileInfo && fileInfo->isHidden());
    const bool isSelected = (opt.state & QStyle::State_Selected) != 0;
    const bool isHovered = (opt.state & QStyle::State_MouseOver) != 0;
    const bool isActive = (opt.state & QStyle::State_Active) != 0
                          || (opt.widget && opt.widget->hasFocus());
    const bool isEditing = (editingIndex_.isValid() && editingIndex_ == index);

    const ItemLayout layout = computeItemLayout(QRectF(opt.rect), opt.font, opt.text);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);

    if(dimHiddenFiles_ && isHidden && !isSelected) {
        painter->setOpacity(0.55);
    }

    // 1. Icon rounded backing plate (macOS Finder style)
    if(isSelected) {
        QColor fill = theme_.iconSelectFill;
        QColor border = theme_.iconSelectBorder;
        if(!isActive) {
            fill.setAlpha(static_cast<int>(fill.alpha() * 0.78));
            border.setAlpha(static_cast<int>(border.alpha() * 0.65));
        }
        painter->setBrush(fill);
        painter->setPen(QPen(border, 1.5));
        painter->drawRoundedRect(layout.iconPlateRect.adjusted(0.75, 0.75, -0.75, -0.75),
                                 layout.plateRadius,
                                 layout.plateRadius);
    }
    else if(isHovered) {
        painter->setBrush(theme_.iconHoverFill);
        painter->setPen(Qt::NoPen);
        painter->drawRoundedRect(layout.iconPlateRect, layout.plateRadius, layout.plateRadius);
    }

    // 2. Crisp HiDPI icon or thumbnail
    const QSize iconSz = iconSize().isValid() ? iconSize() : QSize(64, 64);
    const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    const QIcon::Mode iconMode = (opt.state & QStyle::State_Enabled) ? QIcon::Normal : QIcon::Disabled;
    QPixmap pixmap = opt.icon.pixmap(iconSz, dpr, iconMode, QIcon::Off);

    if(!pixmap.isNull()) {
        const QSizeF logicalSz = QSizeF(pixmap.size()) / pixmap.devicePixelRatioF();
        QSizeF drawSz = logicalSz;
        if(drawSz.width() > layout.iconRect.width() || drawSz.height() > layout.iconRect.height()) {
            drawSz.scale(layout.iconRect.size(), Qt::KeepAspectRatio);
        }
        const QRectF targetRect(
            layout.iconRect.left() + (layout.iconRect.width() - drawSz.width()) * 0.5,
            layout.iconRect.top() + (layout.iconRect.height() - drawSz.height()) * 0.5,
            drawSz.width(),
            drawSz.height());

        const bool candidateThumbnail = fileInfo && !fileInfo->isDir() && !fileInfo->isDesktopEntry();
        if(candidateThumbnail && isOpaqueThumbnailCard(pixmap)) {
            // Subtle white frame & drop shadow on flat photo/document thumbnails like macOS Finder.
            painter->save();
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(0, 0, 0, 72));
            painter->drawRoundedRect(targetRect.translated(0.0, 2.0).adjusted(-1.0, -1.0, 1.0, 1.0), 3.0, 3.0);
            painter->setBrush(Qt::white);
            painter->drawRect(targetRect.adjusted(-1.5, -1.5, 1.5, 1.5));
            painter->restore();
        }

        painter->drawPixmap(targetRect, pixmap, QRectF(pixmap.rect()));

        if(fileInfo) {
            if(showSymlinkBadge_ && fileInfo->isSymlink()) {
                drawSymlinkBadge(painter, targetRect);
            }
            if(showUntrustedBadge_ && fileInfo->isDesktopEntry() && !fileInfo->isTrustable()) {
                drawUntrustedBadge(painter, targetRect);
            }
        }
    }

    // 3. Filename label (skipped while inline editor covers it)
    if(!isEditing && !layout.lines.isEmpty()) {
        if(isSelected) {
            const QColor pillBg = isActive ? theme_.accentColor : theme_.inactivePillColor;
            const QColor pillFg = isActive ? theme_.onAccentColor : theme_.onInactivePillColor;
            drawSelectedPill(painter, layout.lines, pillBg);
            painter->setFont(opt.font);
            painter->setPen(pillFg);
            for(const WrappedLine& line : layout.lines) {
                painter->drawText(line.rect, Qt::AlignCenter, line.text);
            }
        }
        else {
            drawShadowedText(painter, layout.lines, opt.font);
        }
    }

    painter->restore();
}

QWidget* DesktopItemDelegate::createEditor(
    QWidget* parent,
    const QStyleOptionViewItem& option,
    const QModelIndex& index) const {

    QWidget* editor = Fm::FolderItemDelegate::createEditor(parent, option, index);
    if(!editor) {
        return nullptr;
    }

    editingIndex_ = QPersistentModelIndex(index);

    const QString bgHex = theme_.surfaceColor.name(QColor::HexArgb);
    const QString fgHex = theme_.onSurfaceColor.name(QColor::HexArgb);
    const QString accentHex = theme_.accentColor.name(QColor::HexRgb);
    const QString selFgHex = theme_.onAccentColor.name(QColor::HexRgb);

    const QString qss = QStringLiteral(
        "QLineEdit, QTextEdit, QPlainTextEdit {"
        "  background-color: %1;"
        "  color: %2;"
        "  border: 2px solid %3;"
        "  border-radius: 6px;"
        "  padding: 1px 4px;"
        "  selection-background-color: %3;"
        "  selection-color: %4;"
        "}")
                            .arg(bgHex, fgHex, accentHex, selFgHex);
    editor->setStyleSheet(qss);
    editor->setFont(option.font);

    if(auto* le = qobject_cast<QLineEdit*>(editor)) {
        le->setAlignment(Qt::AlignHCenter);
    }
    else if(auto* te = qobject_cast<QTextEdit*>(editor)) {
        te->setAlignment(Qt::AlignHCenter);
        te->setFrameShape(QFrame::NoFrame);
        te->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        te->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }
    else if(auto* pte = qobject_cast<QPlainTextEdit*>(editor)) {
        pte->setFrameShape(QFrame::NoFrame);
        pte->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        pte->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }

    return editor;
}

void DesktopItemDelegate::setEditorData(QWidget* editor, const QModelIndex& index) const {
    Fm::FolderItemDelegate::setEditorData(editor, index);

    const auto fileInfo = index.data(Fm::FolderModel::FileInfoRole).value<std::shared_ptr<const Fm::FileInfo>>();
    const bool isDir = (fileInfo && fileInfo->isDir());

    auto applyStemSelection = [editor, isDir] {
        if(auto* le = qobject_cast<QLineEdit*>(editor)) {
            const int len = ThemePaletteParser::renameSelectionLength(le->text(), isDir);
            le->setSelection(0, len);
        }
        else if(auto* te = qobject_cast<QTextEdit*>(editor)) {
            const int len = ThemePaletteParser::renameSelectionLength(te->toPlainText(), isDir);
            QTextCursor cursor = te->textCursor();
            cursor.setPosition(0);
            cursor.setPosition(len, QTextCursor::KeepAnchor);
            te->setTextCursor(cursor);
        }
        else if(auto* pte = qobject_cast<QPlainTextEdit*>(editor)) {
            const int len = ThemePaletteParser::renameSelectionLength(pte->toPlainText(), isDir);
            QTextCursor cursor = pte->textCursor();
            cursor.setPosition(0);
            cursor.setPosition(len, QTextCursor::KeepAnchor);
            pte->setTextCursor(cursor);
        }
    };

    // Defer by 0ms so Qt's internal focus-in selectAll() does not overwrite our stem selection.
    QTimer::singleShot(0, editor, applyStemSelection);
}

void DesktopItemDelegate::updateEditorGeometry(
    QWidget* editor,
    const QStyleOptionViewItem& option,
    const QModelIndex& index) const {
    if(!editor) {
        return;
    }

    const QString text = index.data(Qt::DisplayRole).toString();
    const ItemLayout layout = computeItemLayout(QRectF(option.rect), option.font, text);
    const QFontMetrics fm(option.font);

    const int width = std::max(100, static_cast<int>(std::ceil(layout.textAreaRect.width())) + 16);
    const int minHeight = qobject_cast<QLineEdit*>(editor)
                              ? (fm.height() + 10)
                              : (fm.height() * std::max(2, maxTextLines_) + 12);
    int x = static_cast<int>(std::lround(option.rect.center().x() - width * 0.5));
    const int y = static_cast<int>(std::lround(layout.textAreaRect.top() - 3.0));

    if(const QWidget* parent = editor->parentWidget()) {
        x = std::clamp(x, 2, std::max(2, parent->width() - width - 2));
    }

    editor->setGeometry(x, y, width, minHeight);
}

void DesktopItemDelegate::destroyEditor(QWidget* editor, const QModelIndex& index) const {
    if(editingIndex_ == index) {
        editingIndex_ = QPersistentModelIndex();
    }
    Fm::FolderItemDelegate::destroyEditor(editor, index);
    if(auto* view = qobject_cast<QAbstractItemView*>(parent())) {
        if(view->viewport()) {
            view->viewport()->update(view->visualRect(index));
        }
    }
}

} // namespace NoctaliaDesktop
