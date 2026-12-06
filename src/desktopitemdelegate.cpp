/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "desktopitemdelegate.h"

#include "phase5core.h"
#include "stackproxymodel.h"
#include "volumesource.h"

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
#include <vector>

#include <libfm-qt6/core/fileinfo.h>
#include <libfm-qt6/foldermodel.h>

namespace NoctaliaDesktop {

namespace {

constexpr qreal kIconTextGap = 5.0;
constexpr qreal kPillPadX = 6.5;
constexpr qreal kPillPadY = 1.8;
constexpr qreal kPillRadius = 5.5;
constexpr qreal kTagDotDiameter = 7.4;
constexpr qreal kTagDotStep = 5.0;
constexpr qreal kTagDotGap = 4.0;

qreal tagDotsSpanWidth(int count) {
    if(count <= 0) {
        return 0.0;
    }
    return kTagDotDiameter + static_cast<qreal>(std::min(count, 3) - 1) * kTagDotStep;
}

int platePadXForIcon(int iconWidth) {
    return std::clamp(static_cast<int>(std::lround(iconWidth * 0.14)), 5, 11);
}

int platePadYForIcon(int iconHeight) {
    return std::clamp(static_cast<int>(std::lround(iconHeight * 0.11)), 4, 9);
}

qreal plateRadiusForIcon(int iconWidth) {
    return std::clamp(iconWidth * 0.16, 6.0, 14.0);
}

int labelWidthForIcon(int iconWidth, const QFontMetricsF& fm) {
    const int plateW = iconWidth + 2 * platePadXForIcon(iconWidth);
    // Keep small icons (e.g. 24-36px) wide enough for ~8 Latin / 6 CJK chars so names
    // do not split mid-word ("DeepSee / k") or truncate extensions to "...df".
    const int fontFloor = std::clamp(
        static_cast<int>(std::ceil(fm.horizontalAdvance(QStringLiteral("MMMMMMMM")) * 0.96)),
        84,
        112);
    return std::max({fontFloor, plateW + 24, static_cast<int>(std::lround(iconWidth * 1.72))});
}

// Fast 2-pass separable box blur over an 8-bit alpha mask (approximates smooth Gaussian halo).
void boxBlurAlpha8(QImage& mask, int radius) {
    if(radius <= 0 || mask.isNull() || mask.format() != QImage::Format_Alpha8) {
        return;
    }
    const int w = mask.width();
    const int h = mask.height();
    const int diameter = 2 * radius + 1;
    std::vector<uchar> tmp(static_cast<size_t>(w) * static_cast<size_t>(h), 0);

    for(int pass = 0; pass < 2; ++pass) {
        // Horizontal pass -> tmp
        for(int y = 0; y < h; ++y) {
            const uchar* src = mask.constScanLine(y);
            uchar* dst = tmp.data() + static_cast<size_t>(y) * static_cast<size_t>(w);
            int sum = src[0] * (radius + 1);
            for(int i = 1; i <= radius; ++i) {
                sum += src[std::min(i, w - 1)];
            }
            for(int x = 0; x < w; ++x) {
                dst[x] = static_cast<uchar>(sum / diameter);
                const int remX = std::max(0, x - radius);
                const int addX = std::min(w - 1, x + radius + 1);
                sum += src[addX] - src[remX];
            }
        }
        // Vertical pass -> mask
        for(int x = 0; x < w; ++x) {
            int sum = tmp[static_cast<size_t>(x)] * (radius + 1);
            for(int i = 1; i <= radius; ++i) {
                const int sy = std::min(i, h - 1);
                sum += tmp[static_cast<size_t>(sy) * static_cast<size_t>(w) + static_cast<size_t>(x)];
            }
            for(int y = 0; y < h; ++y) {
                mask.scanLine(y)[x] = static_cast<uchar>(sum / diameter);
                const int remY = std::max(0, y - radius);
                const int addY = std::min(h - 1, y + radius + 1);
                sum += tmp[static_cast<size_t>(addY) * static_cast<size_t>(w) + static_cast<size_t>(x)]
                       - tmp[static_cast<size_t>(remY) * static_cast<size_t>(w) + static_cast<size_t>(x)];
            }
        }
    }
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
      labelBackdropStyle_(LabelBackdropStyle::ScrimPill),
      haloRadius_(4),
      haloStrength_(100),
      showUntrustedBadge_(false),
      showSymlinkBadge_(true),
      showTagDots_(true),
      dimHiddenFiles_(true),
      editingIndex_(),
      cachedIconSize_(),
      tightBoundsByFile_(),
      tightBoundsByKey_(),
      opaqueByFile_(),
      opaqueByKey_(),
      tagColorsByFile_(),
      haloPixmapCache_() {
}

DesktopItemDelegate::~DesktopItemDelegate() = default;

void DesktopItemDelegate::invalidateIconCaches() {
    tightBoundsByFile_.clear();
    tightBoundsByKey_.clear();
    opaqueByFile_.clear();
    opaqueByKey_.clear();
    tagColorsByFile_.clear();
    haloPixmapCache_.clear();
}

void DesktopItemDelegate::invalidateIconCacheForFile(const QString& fileName) {
    if(fileName.isEmpty()) {
        return;
    }
    tightBoundsByFile_.remove(fileName);
    opaqueByFile_.remove(fileName);
}

void DesktopItemDelegate::invalidateTagCacheForFile(const QString& fileName) {
    if(fileName.isEmpty()) {
        tagColorsByFile_.clear();
        return;
    }
    tagColorsByFile_.remove(fileName);
}

void DesktopItemDelegate::ensureCacheIconSize(const QSize& iconSz) const {
    if(cachedIconSize_ != iconSz) {
        cachedIconSize_ = iconSz;
        tightBoundsByFile_.clear();
        tightBoundsByKey_.clear();
        opaqueByFile_.clear();
        opaqueByKey_.clear();
    }
}

void DesktopItemDelegate::drawCountBadge(
    QPainter* painter,
    const QRectF& plateRect,
    int count,
    bool selected) const {
    drawStackCountBadge(painter, plateRect, count, selected);
}

bool DesktopItemDelegate::isOpaqueCardCached(
    const QPixmap& pixmap,
    const QString& fileKey,
    quint64 mtime,
    quint64 fileSize) const {
    if(pixmap.isNull() || pixmap.width() < 24 || pixmap.height() < 24) {
        return false;
    }
    const QSize iconSz = iconSize().isValid() ? iconSize() : QSize(64, 64);
    ensureCacheIconSize(iconSz);

    if(!fileKey.isEmpty()) {
        const auto it = opaqueByFile_.constFind(fileKey);
        if(it != opaqueByFile_.cend()
           && it->mtime == mtime
           && it->fileSize == fileSize
           && it->pixmapSize == pixmap.size()) {
            return it->opaque;
        }
        const bool opaque = isOpaqueThumbnailCard(pixmap);
        if(opaqueByFile_.size() >= 512) {
            opaqueByFile_.clear();
        }
        opaqueByFile_.insert(fileKey, CachedOpaqueFlag{mtime, fileSize, pixmap.size(), opaque});
        return opaque;
    }

    const qint64 key = pixmap.cacheKey();
    const auto it = opaqueByKey_.constFind(key);
    if(it != opaqueByKey_.cend()) {
        return it.value();
    }
    const bool opaque = isOpaqueThumbnailCard(pixmap);
    if(opaqueByKey_.size() >= 256) {
        opaqueByKey_.clear();
    }
    opaqueByKey_.insert(key, opaque);
    return opaque;
}

void DesktopItemDelegate::setTheme(const DesktopTheme& theme) {
    theme_ = theme;
    setShadowColor(theme.labelShadowColor);
    haloPixmapCache_.clear();
}

void DesktopItemDelegate::setMaxTextLines(int lines) {
    maxTextLines_ = std::clamp(lines, 1, 4);
    haloPixmapCache_.clear();
}

void DesktopItemDelegate::setLabelBackdropStyle(LabelBackdropStyle style) {
    if(labelBackdropStyle_ != style) {
        labelBackdropStyle_ = style;
        haloPixmapCache_.clear();
    }
}

void DesktopItemDelegate::setHaloRadius(int radiusPx) {
    const int clamped = std::clamp(radiusPx, 1, 10);
    if(haloRadius_ != clamped) {
        haloRadius_ = clamped;
        haloPixmapCache_.clear();
    }
}

void DesktopItemDelegate::setHaloStrength(int strengthPercent) {
    const int clamped = std::clamp(strengthPercent, 0, 200);
    if(haloStrength_ != clamped) {
        haloStrength_ = clamped;
        haloPixmapCache_.clear();
    }
}

QFont DesktopItemDelegate::effectiveLabelFont(const QFont& baseFont) {
    QFont f = baseFont;
    // Match macOS Finder desktop typography: bump default Normal weight (400) gently to Medium (500)
    // so thin Latin and CJK strokes remain crisp over bright or textured wallpapers.
    if(f.weight() == QFont::Normal) {
        f.setWeight(QFont::Medium);
    }
    return f;
}

void DesktopItemDelegate::setShowUntrustedBadge(bool show) {
    showUntrustedBadge_ = show;
}

void DesktopItemDelegate::setShowSymlinkBadge(bool show) {
    showSymlinkBadge_ = show;
}

void DesktopItemDelegate::setShowTagDots(bool show) {
    showTagDots_ = show;
}

void DesktopItemDelegate::setDimHiddenFiles(bool dim) {
    dimHiddenFiles_ = dim;
    setShadowHidden(dim);
}

QSize DesktopItemDelegate::computeCellSize(const QFont& font) const {
    const QSize iconSz = iconSize().isValid() ? iconSize() : QSize(64, 64);
    const QSize margins = getMargins();
    const QFont labelFont = effectiveLabelFont(font);
    const QFontMetricsF fm(labelFont);

    const int plateH = iconSz.height() + 2 * platePadYForIcon(iconSz.height());
    const int textW = labelWidthForIcon(iconSz.width(), fm);
    const qreal lineH = std::ceil(fm.height());

    const int cellW = textW + 2 * margins.width() + static_cast<int>(std::ceil(2.0 * kPillPadX));
    const int cellH = margins.height()
                      + plateH
                      + static_cast<int>(std::ceil(kIconTextGap))
                      + static_cast<int>(std::ceil(maxTextLines_ * lineH + 2.0 * kPillPadY))
                      + margins.height()
                      + 3;
    return QSize(cellW, cellH);
}

void DesktopItemDelegate::computeIconRects(
    const QRectF& cellRect,
    QRectF& iconPlateRect,
    QRectF& iconRect,
    qreal& textTop) const {
    const QSize iconSz = iconSize().isValid() ? iconSize() : QSize(64, 64);
    const QSize margins = getMargins();
    const int padX = platePadXForIcon(iconSz.width());
    const int padY = platePadYForIcon(iconSz.height());
    const qreal plateW = iconSz.width() + 2 * padX;
    const qreal plateH = iconSz.height() + 2 * padY;

    iconPlateRect = QRectF(
        cellRect.left() + (cellRect.width() - plateW) * 0.5,
        cellRect.top() + margins.height(),
        plateW,
        plateH);

    iconRect = QRectF(
        iconPlateRect.left() + padX,
        iconPlateRect.top() + padY,
        iconSz.width(),
        iconSz.height());

    textTop = iconPlateRect.bottom() + kIconTextGap;
}

QVector<QColor> DesktopItemDelegate::tagColorsForIndex(const QModelIndex& index) const {
    if(!showTagDots_ || !index.isValid()) {
        return {};
    }
    if(index.data(DesktopStackProxyModel::StackIsCollapsedRole).toBool()) {
        return {};
    }
    const auto fileInfo = index.data(Fm::FolderModel::FileInfoRole).value<std::shared_ptr<const Fm::FileInfo>>();
    if(!fileInfo || !fileInfo->isNative()) {
        return {};
    }
    const QString fileName = QString::fromStdString(fileInfo->name());
    if(fileName.isEmpty() || VolumeClassifier::isVolumeShortcutFileName(fileName)) {
        return {};
    }
    const quint64 mtime = fileInfo->mtime();
    const quint64 ctime = fileInfo->ctime();
    const auto it = tagColorsByFile_.constFind(fileName);
    if(it != tagColorsByFile_.cend() && it->mtime == mtime && it->ctime == ctime) {
        return it->colors;
    }

    QVector<QColor> colors;
    if(const auto localPath = fileInfo->path().localPath()) {
        const QStringList tags = FileTagUtils::readNativeTags(QString::fromUtf8(localPath.get()));
        const QVector<ColorTagDef> defs = FileTagUtils::extractColorTags(tags, 3);
        colors.reserve(defs.size());
        for(const ColorTagDef& def : defs) {
            colors.push_back(def.color);
        }
    }

    if(tagColorsByFile_.size() >= 512) {
        tagColorsByFile_.clear();
    }
    tagColorsByFile_.insert(fileName, CachedTagColors{mtime, ctime, colors});
    return colors;
}

void DesktopItemDelegate::drawTagDots(
    QPainter* painter,
    const QRectF& tagDotsRect,
    const QVector<QColor>& colors,
    bool selected) const {
    if(!painter || colors.isEmpty() || tagDotsRect.isEmpty()) {
        return;
    }
    const int count = std::min<int>(3, static_cast<int>(colors.size()));
    const qreal topY = tagDotsRect.top() + (tagDotsRect.height() - kTagDotDiameter) * 0.5;
    const QColor shadowColor(0, 0, 0, selected ? 68 : 96);
    const QColor rimColor = (!selected && labelBackdropStyle_ == LabelBackdropStyle::ThemePill && !theme_.isDark)
                                ? QColor(255, 255, 255, 245)
                                : QColor(255, 255, 255, 228);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    // Draw back-to-front so the primary (leftmost) tag dot layers on top like macOS Finder.
    for(int i = count - 1; i >= 0; --i) {
        const QRectF dotRect(
            tagDotsRect.left() + static_cast<qreal>(i) * kTagDotStep,
            topY,
            kTagDotDiameter,
            kTagDotDiameter);
        painter->setPen(Qt::NoPen);
        painter->setBrush(shadowColor);
        painter->drawEllipse(dotRect.adjusted(-0.25, -0.25, 0.25, 0.25).translated(0.0, 0.75));
        painter->setBrush(colors.at(i));
        painter->setPen(QPen(rimColor, 1.0));
        painter->drawEllipse(dotRect);
    }
    painter->restore();
}

DesktopItemDelegate::ItemLayout DesktopItemDelegate::computeItemLayout(
    const QRectF& cellRect,
    const QFont& font,
    const QString& text,
    int tagDotCount) const {

    ItemLayout layout;
    const QSize iconSz = iconSize().isValid() ? iconSize() : QSize(64, 64);
    const QSize margins = getMargins();
    qreal textTop = 0.0;
    layout.plateRadius = plateRadiusForIcon(iconSz.width());
    computeIconRects(cellRect, layout.iconPlateRect, layout.iconRect, textTop);

    const QFont labelFont = effectiveLabelFont(font);
    const qreal maxTextW = std::max<qreal>(24.0, cellRect.width() - 2.0 * (margins.width() + kPillPadX));
    const QFontMetricsF fm(labelFont);
    const qreal lineH = std::ceil(fm.height());
    layout.textAreaRect = QRectF(
        cellRect.left() + (cellRect.width() - maxTextW) * 0.5,
        textTop,
        maxTextW,
        maxTextLines_ * lineH);

    if(text.isEmpty()) {
        return layout;
    }

    const int clampedDots = std::clamp(tagDotCount, 0, 3);
    const qreal dotsSpan = tagDotsSpanWidth(clampedDots);
    const qreal firstLineReserve = (clampedDots > 0) ? (dotsSpan + kTagDotGap) : 0.0;

    QTextLayout textLayout(text, labelFont);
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
        const qreal reserveW = (i == 0) ? firstLineReserve : 0.0;
        const qreal lineMaxW = std::max<qreal>(16.0, maxTextW - reserveW);
        line.setLineWidth(lineMaxW);
        const int start = line.textStart();
        const int len = line.textLength();
        const bool isLastAllowed = (i == maxTextLines_ - 1);
        const bool hasRemainder = (start + len < text.size());

        QString lineStr;
        if(isLastAllowed && hasRemainder) {
            const QString remaining = text.mid(start).simplified();
            // macOS Finder middle-elision keeps both the filename prefix and its extension visible.
            lineStr = fm.elidedText(remaining, Qt::ElideMiddle, lineMaxW);
        }
        else {
            lineStr = text.mid(start, len).trimmed();
        }

        const qreal advanceW = std::min(lineMaxW, std::ceil(fm.horizontalAdvance(lineStr)) + 1.0);
        const qreal totalW = reserveW + advanceW;
        const qreal contentLeft = cellRect.left() + (cellRect.width() - totalW) * 0.5;
        const QRectF textRect(contentLeft + reserveW, y, advanceW, lineH);
        const QRectF pillRect(contentLeft, y, totalW, lineH);
        if(i == 0 && clampedDots > 0) {
            layout.tagDotsRect = QRectF(contentLeft, y, dotsSpan, lineH);
        }
        layout.lines.push_back(WrappedLine{lineStr, textRect, pillRect});
        layout.textUnionRect = layout.textUnionRect.isNull()
                                   ? pillRect
                                   : layout.textUnionRect.united(pillRect);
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
    const int dotCount = static_cast<int>(tagColorsForIndex(index).size());
    const ItemLayout layout = computeItemLayout(QRectF(visualRect), font, text, dotCount);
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

QRectF DesktopItemDelegate::computeTightIconRect(const QRectF& iconRect, const QModelIndex& index) const {
    if(!index.isValid() || iconRect.isEmpty()) {
        return iconRect;
    }
    const QSize iconSz = iconSize().isValid() ? iconSize() : QSize(64, 64);
    ensureCacheIconSize(iconSz);

    const auto fileInfo = index.data(Fm::FolderModel::FileInfoRole).value<std::shared_ptr<const Fm::FileInfo>>();
    const QString fileKey = fileInfo ? QString::fromStdString(fileInfo->name()) : QString();
    const quint64 mtime = fileInfo ? fileInfo->mtime() : 0;
    const quint64 fileSize = fileInfo ? fileInfo->size() : 0;

    if(!fileKey.isEmpty()) {
        const auto it = tightBoundsByFile_.constFind(fileKey);
        if(it != tightBoundsByFile_.cend() && it->mtime == mtime && it->fileSize == fileSize) {
            return it->relRect.translated(iconRect.topLeft());
        }
    }

    const QIcon icon = index.data(Qt::DecorationRole).value<QIcon>();
    if(icon.isNull()) {
        return iconRect;
    }
    const QPixmap pm = icon.pixmap(iconSz, 1.0, QIcon::Normal, QIcon::Off);
    if(pm.isNull()) {
        return iconRect;
    }

    const qint64 pmKey = pm.cacheKey();
    if(fileKey.isEmpty()) {
        const auto kIt = tightBoundsByKey_.constFind(pmKey);
        if(kIt != tightBoundsByKey_.cend()) {
            return kIt.value().translated(iconRect.topLeft());
        }
    }

    QSizeF drawSz = QSizeF(pm.size()) / pm.devicePixelRatioF();
    if(drawSz.width() > iconRect.width() || drawSz.height() > iconRect.height()) {
        drawSz.scale(iconRect.size(), Qt::KeepAspectRatio);
    }
    const QRectF relTarget(
        (iconRect.width() - drawSz.width()) * 0.5,
        (iconRect.height() - drawSz.height()) * 0.5,
        drawSz.width(),
        drawSz.height());
    const QRectF relClip(-2.0, -2.0, iconRect.width() + 4.0, iconRect.height() + 4.0);

    QRectF relResult = relTarget;
    const QImage img = pm.toImage();
    if(img.isNull() || !img.hasAlphaChannel()) {
        relResult = relTarget.adjusted(-1.5, -1.5, 1.5, 1.5).intersected(relClip);
    }
    else {
        const int w = img.width();
        const int h = img.height();
        int minX = w;
        int minY = h;
        int maxX = -1;
        int maxY = -1;
        constexpr int kAlphaThreshold = 24;
        const bool fastArgb = (img.format() == QImage::Format_ARGB32
                               || img.format() == QImage::Format_ARGB32_Premultiplied);
        for(int y = 0; y < h; ++y) {
            if(fastArgb) {
                const QRgb* scan = reinterpret_cast<const QRgb*>(img.constScanLine(y));
                for(int x = 0; x < w; ++x) {
                    if(qAlpha(scan[x]) > kAlphaThreshold) {
                        minX = std::min(minX, x);
                        maxX = std::max(maxX, x);
                        minY = std::min(minY, y);
                        maxY = std::max(maxY, y);
                    }
                }
            }
            else {
                for(int x = 0; x < w; ++x) {
                    if(qAlpha(img.pixel(x, y)) > kAlphaThreshold) {
                        minX = std::min(minX, x);
                        maxX = std::max(maxX, x);
                        minY = std::min(minY, y);
                        maxY = std::max(maxY, y);
                    }
                }
            }
        }
        if(maxX >= minX && maxY >= minY && w > 0 && h > 0) {
            const qreal sx = relTarget.width() / static_cast<qreal>(w);
            const qreal sy = relTarget.height() / static_cast<qreal>(h);
            const QRectF tight(
                relTarget.left() + minX * sx,
                relTarget.top() + minY * sy,
                (maxX - minX + 1) * sx,
                (maxY - minY + 1) * sy);
            relResult = tight.adjusted(-1.5, -1.5, 1.5, 1.5).intersected(relClip);
        }
    }

    if(!fileKey.isEmpty()) {
        if(tightBoundsByFile_.size() >= 512) {
            tightBoundsByFile_.clear();
        }
        tightBoundsByFile_.insert(fileKey, CachedTightBounds{mtime, fileSize, relResult});
    }
    else {
        if(tightBoundsByKey_.size() >= 256) {
            tightBoundsByKey_.clear();
        }
        tightBoundsByKey_.insert(pmKey, relResult);
    }

    return relResult.translated(iconRect.topLeft());
}

bool DesktopItemDelegate::isPointOnItem(
    const QRect& visualRect,
    const QFont& font,
    const QModelIndex& index,
    const QPoint& pos,
    bool strictPass) const {
    if(!index.isValid() || !visualRect.contains(pos)) {
        return false;
    }

    // Fast path: avoid QTextLayout wrapping when the pointer is strictly inside the icon band.
    QRectF iconPlateRect;
    QRectF iconRect;
    qreal textTop = 0.0;
    computeIconRects(QRectF(visualRect), iconPlateRect, iconRect, textTop);
    const QPointF pt(pos);

    if(pt.y() < textTop - kPillPadY) {
        if(strictPass) {
            if(!iconRect.adjusted(-2.0, -2.0, 2.0, 2.0).contains(pt)) {
                return false;
            }
            return computeTightIconRect(iconRect, index).contains(pt);
        }
        if(iconPlateRect.contains(pt)) {
            return true;
        }
        if(pt.y() < iconPlateRect.bottom()) {
            return false;
        }
    }

    const QString text = index.data(Qt::DisplayRole).toString();
    const int dotCount = static_cast<int>(tagColorsForIndex(index).size());
    const ItemLayout layout = computeItemLayout(QRectF(visualRect), font, text, dotCount);

    for(const WrappedLine& line : layout.lines) {
        const QRectF pill = line.pillRect.adjusted(-kPillPadX, -kPillPadY, kPillPadX, kPillPadY);
        if(pill.contains(pt)) {
            return true;
        }
    }

    if(strictPass) {
        return false;
    }

    if(!layout.lines.isEmpty()) {
        const QRectF firstPill = layout.lines.constFirst().pillRect.adjusted(-kPillPadX, -kPillPadY, kPillPadX, kPillPadY);
        const qreal bridgeLeft = std::max(layout.iconPlateRect.left(), firstPill.left());
        const qreal bridgeRight = std::min(layout.iconPlateRect.right(), firstPill.right());
        if(bridgeRight > bridgeLeft) {
            const QRectF bridge(
                bridgeLeft,
                layout.iconPlateRect.bottom(),
                bridgeRight - bridgeLeft,
                std::max<qreal>(0.0, firstPill.top() - layout.iconPlateRect.bottom()));
            if(bridge.contains(pt)) {
                return true;
            }
        }
    }
    return false;
}

bool DesktopItemDelegate::intersectsMarquee(
    const QRect& visualRect,
    const QFont& font,
    const QModelIndex& index,
    const QRect& marqueeRect) const {
    if(!index.isValid() || marqueeRect.isEmpty() || !visualRect.intersects(marqueeRect)) {
        return false;
    }
    const QString text = index.data(Qt::DisplayRole).toString();
    const int dotCount = static_cast<int>(tagColorsForIndex(index).size());
    const ItemLayout layout = computeItemLayout(QRectF(visualRect), font, text, dotCount);
    const QRectF mr(marqueeRect);

    for(const WrappedLine& line : layout.lines) {
        if(line.pillRect.adjusted(-kPillPadX, -kPillPadY, kPillPadX, kPillPadY).intersects(mr)) {
            return true;
        }
    }
    if(layout.iconRect.adjusted(-2.0, -2.0, 2.0, 2.0).intersects(mr)) {
        return computeTightIconRect(layout.iconRect, index).intersects(mr);
    }
    return false;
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

void DesktopItemDelegate::drawStackCountBadge(
    QPainter* painter,
    const QRectF& plateRect,
    int count,
    bool selected) const {
    if(count <= 1) {
        return;
    }
    const QString text = (count > 99) ? QStringLiteral("99+") : QString::number(count);
    const qreal badgeH = std::clamp(plateRect.height() * 0.24, 15.0, 20.0);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    QFont f = painter->font();
    f.setBold(true);
    f.setPixelSize(std::max(9, static_cast<int>(std::round(badgeH * 0.62))));
    painter->setFont(f);

    const QFontMetricsF fm(f);
    const qreal badgeW = std::max(badgeH, std::ceil(fm.horizontalAdvance(text)) + badgeH * 0.58);
    const QRectF badgeRect(
        plateRect.right() - badgeW - 1.5,
        plateRect.top() + 1.5,
        badgeW,
        badgeH);
    const qreal radius = badgeH * 0.5;

    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(0, 0, 0, 75));
    painter->drawRoundedRect(badgeRect.translated(0.0, 1.0), radius, radius);

    if(selected) {
        painter->setBrush(theme_.accentColor);
        painter->setPen(QPen(QColor(255, 255, 255, 220), 1.0));
        painter->drawRoundedRect(badgeRect, radius, radius);
        painter->setPen(theme_.onAccentColor);
    }
    else {
        const QColor fill = theme_.isDark ? QColor(28, 32, 42, 218) : QColor(24, 28, 36, 198);
        painter->setBrush(fill);
        painter->setPen(QPen(QColor(255, 255, 255, 195), 0.9));
        painter->drawRoundedRect(badgeRect, radius, radius);
        painter->setPen(Qt::white);
    }
    painter->drawText(badgeRect, Qt::AlignCenter, text);
    painter->restore();
}

void DesktopItemDelegate::drawCollapsedStackFan(
    QPainter* painter,
    const QRectF& iconRect,
    const QVariantList& previewIcons,
    const QIcon& fallbackIcon,
    qreal dpr,
    QIcon::Mode iconMode) const {

    QVector<QIcon> icons;
    icons.reserve(3);
    for(const QVariant& v : previewIcons) {
        const QIcon ic = v.value<QIcon>();
        if(!ic.isNull()) {
            icons.push_back(ic);
        }
        if(icons.size() >= 3) {
            break;
        }
    }
    if(icons.isEmpty() && !fallbackIcon.isNull()) {
        icons.push_back(fallbackIcon);
    }

    const int layerCount = std::clamp(static_cast<int>(icons.size()), 1, 3);
    const qreal scale = iconRect.width() / 64.0;
    const QSizeF cardSz(iconRect.width() * 0.80, iconRect.height() * 0.80);
    const QPointF center = iconRect.center() + QPointF(0.0, 1.5 * scale);
    const QSize pixReq(
        std::max(16, static_cast<int>(std::ceil(cardSz.width()))),
        std::max(16, static_cast<int>(std::ceil(cardSz.height()))));

    struct FanLayer {
        qreal angleDeg;
        qreal dx;
        qreal dy;
        qreal opacity;
    };
    static constexpr FanLayer kLayers[3] = {
        {0.0, 0.0, 0.0, 1.0},       // front cover
        {6.5, 3.6, -1.8, 0.92},     // middle card peeking right
        {-7.5, -3.8, -3.0, 0.84}    // deepest card peeking left
    };

    const qreal cardRadius = std::clamp(cardSz.width() * 0.14, 4.0, 9.0);
    const QColor glassFill = theme_.isDark ? QColor(42, 46, 58, 224) : QColor(248, 250, 254, 232);
    const QColor glassBorder = theme_.isDark ? QColor(255, 255, 255, 92) : QColor(0, 0, 0, 56);

    for(int i = layerCount - 1; i >= 0; --i) {
        const FanLayer& layer = kLayers[i];
        const QPixmap pm = icons[i].pixmap(pixReq, dpr, iconMode, QIcon::Off);
        const bool isThumb = !pm.isNull() && isOpaqueCardCached(pm, QString(), 0, 0);

        QRectF cardRect(-cardSz.width() * 0.5, -cardSz.height() * 0.5, cardSz.width(), cardSz.height());
        if(isThumb) {
            QSizeF fitted = QSizeF(pm.size()) / pm.devicePixelRatioF();
            fitted.scale(cardSz, Qt::KeepAspectRatio);
            const qreal minSide = cardSz.width() * 0.52;
            fitted.setWidth(std::max(fitted.width(), minSide));
            fitted.setHeight(std::max(fitted.height(), minSide));
            cardRect = QRectF(-fitted.width() * 0.5, -fitted.height() * 0.5, fitted.width(), fitted.height());
        }

        painter->save();
        painter->setOpacity(painter->opacity() * layer.opacity);
        painter->translate(center.x() + layer.dx * scale, center.y() + layer.dy * scale);
        painter->rotate(layer.angleDeg);

        // Soft grounding shadow per card
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(0, 0, 0, i == 0 ? 78 : 54));
        painter->drawRoundedRect(
            cardRect.translated(0.0, (i == 0 ? 2.2 : 1.5) * scale).adjusted(-1.0, -1.0, 1.0, 1.0),
            cardRadius,
            cardRadius);

        if(isThumb) {
            painter->setBrush(Qt::white);
            painter->setPen(QPen(QColor(0, 0, 0, 48), 0.75));
            painter->drawRoundedRect(cardRect.adjusted(-1.5, -1.5, 1.5, 1.5), 3.0, 3.0);
            painter->drawPixmap(cardRect, pm, QRectF(pm.rect()));
        }
        else {
            painter->setBrush(glassFill);
            painter->setPen(QPen(glassBorder, 1.0));
            painter->drawRoundedRect(cardRect, cardRadius, cardRadius);
            if(!pm.isNull()) {
                const qreal inset = std::max<qreal>(3.0, cardSz.width() * 0.14);
                const QRectF inner = cardRect.adjusted(inset, inset, -inset, -inset);
                QSizeF drawSz = QSizeF(pm.size()) / pm.devicePixelRatioF();
                drawSz.scale(inner.size(), Qt::KeepAspectRatio);
                const QRectF dst(
                    inner.center().x() - drawSz.width() * 0.5,
                    inner.center().y() - drawSz.height() * 0.5,
                    drawSz.width(),
                    drawSz.height());
                painter->drawPixmap(dst, pm, QRectF(pm.rect()));
            }
        }
        painter->restore();
    }
}

void DesktopItemDelegate::paintExpandedStackHeader(
    QPainter* painter,
    const QRect& cellRect,
    const QFont& font,
    const QString& title,
    int count,
    bool hovered) const {
    if(!painter || cellRect.isEmpty()) {
        return;
    }

    const ItemLayout layout = computeItemLayout(QRectF(cellRect), font, title);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);

    if(hovered) {
        painter->setBrush(theme_.iconHoverFill);
        painter->setPen(QPen(theme_.iconSelectBorder, 1.0));
        painter->drawRoundedRect(
            layout.iconPlateRect.adjusted(0.5, 0.5, -0.5, -0.5),
            layout.plateRadius,
            layout.plateRadius);
    }

    const qreal inset = std::max<qreal>(3.0, layout.iconRect.width() * 0.08);
    const QRectF card = layout.iconRect.adjusted(inset, inset, -inset, -inset);
    const qreal radius = std::clamp(card.width() * 0.22, 6.0, 14.0);

    // Subtle fanned back sheet edge hinting at collapse action
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(0, 0, 0, 56));
    painter->drawRoundedRect(card.translated(0.0, 2.0), radius, radius);

    QColor backSheet = theme_.isDark ? QColor(255, 255, 255, 42) : QColor(255, 255, 255, 130);
    painter->setBrush(backSheet);
    painter->drawRoundedRect(card.adjusted(4.0, -3.0, -4.0, -card.height() * 0.65), radius * 0.6, radius * 0.6);

    QColor cardBg = theme_.surfaceColor;
    cardBg.setAlpha(hovered ? 214 : 178);
    QColor cardBorder = hovered ? theme_.accentColor
                                : (theme_.isDark ? QColor(255, 255, 255, 96) : QColor(0, 0, 0, 54));
    painter->setBrush(cardBg);
    painter->setPen(QPen(cardBorder, hovered ? 1.6 : 1.0));
    painter->drawRoundedRect(card, radius, radius);

    // Collapse chevron pointing upward (macOS Finder expanded stack header cue)
    const qreal cw = card.width() * 0.36;
    const qreal ch = card.height() * 0.20;
    const QPointF mid = card.center() + QPointF(0.0, ch * 0.12);
    QPainterPath chevron;
    chevron.moveTo(mid.x() - cw * 0.5, mid.y() + ch * 0.45);
    chevron.lineTo(mid.x(), mid.y() - ch * 0.55);
    chevron.lineTo(mid.x() + cw * 0.5, mid.y() + ch * 0.45);

    QColor fg = hovered ? theme_.accentColor : theme_.onSurfaceColor;
    fg.setAlpha(235);
    painter->setPen(QPen(fg, std::clamp(card.width() * 0.065, 2.0, 3.4), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(chevron);

    drawStackCountBadge(painter, layout.iconPlateRect, count, hovered);

    if(!layout.lines.isEmpty()) {
        drawLabelWithBackdrop(painter, layout.lines, effectiveLabelFont(font));
    }
    painter->restore();
}

QPainterPath DesktopItemDelegate::buildMergedPillPath(
    const QVector<WrappedLine>& lines,
    qreal padX,
    qreal padY,
    qreal radius) {
    QPainterPath merged;
    merged.setFillRule(Qt::WindingFill);
    for(int i = 0; i < lines.size(); ++i) {
        const qreal extraBottom = (i + 1 < lines.size()) ? 1.8 : 0.0;
        const QRectF pillRect = lines[i].pillRect.adjusted(
            -padX,
            -padY,
            padX,
            padY + extraBottom);
        QPainterPath linePath;
        linePath.addRoundedRect(pillRect, radius, radius);
        merged = (i == 0) ? linePath : merged.united(linePath);
    }
    return merged;
}

void DesktopItemDelegate::drawSelectedPill(
    QPainter* painter,
    const QVector<WrappedLine>& lines,
    const QColor& fillColor) const {
    if(lines.isEmpty()) {
        return;
    }

    const QPainterPath merged = buildMergedPillPath(lines, kPillPadX, kPillPadY, kPillRadius);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    // Subtle grounding shadow beneath the selected pill for contrast on bright wallpapers.
    painter->setBrush(QColor(0, 0, 0, 56));
    painter->drawPath(merged.translated(0.0, 1.0));
    painter->setBrush(fillColor);
    painter->drawPath(merged);
    painter->restore();
}

void DesktopItemDelegate::drawBlurredHaloText(
    QPainter* painter,
    const QVector<WrappedLine>& lines,
    const QFont& font,
    const QColor& textColor,
    const QColor& haloColor) const {
    if(lines.isEmpty()) {
        return;
    }

    if(haloStrength_ <= 0 || haloColor.alpha() <= 0) {
        painter->save();
        painter->setRenderHint(QPainter::TextAntialiasing, true);
        painter->setFont(font);
        painter->setPen(textColor);
        for(const WrappedLine& line : lines) {
            painter->drawText(line.rect.adjusted(-1.0, 0.0, 1.0, 0.0), Qt::AlignCenter, line.text);
        }
        painter->restore();
        return;
    }

    const qreal dpr = (painter->device() && painter->device()->devicePixelRatioF() > 0.0)
                          ? painter->device()->devicePixelRatioF()
                          : 1.0;

    QRectF unionRect = lines.constFirst().rect;
    QString keyText;
    for(const WrappedLine& line : lines) {
        unionRect = unionRect.united(line.rect);
        keyText.append(line.text);
        keyText.append(QLatin1Char('\n'));
    }

    const int haloPadLogical = std::clamp(haloRadius_ * 2 + 1, 4, 18);
    const QRectF logicalBox = unionRect.adjusted(-haloPadLogical, -haloPadLogical, haloPadLogical, haloPadLogical);
    const int firstLineShift = static_cast<int>(std::lround((lines.constFirst().rect.left() - unionRect.left()) * 2.0));
    const QString cacheKey = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8|%9")
                                 .arg(keyText,
                                      font.key(),
                                      textColor.name(QColor::HexArgb),
                                      haloColor.name(QColor::HexArgb))
                                 .arg(static_cast<int>(std::lround(logicalBox.width())))
                                 .arg(static_cast<int>(std::lround(dpr * 100.0)))
                                 .arg(haloRadius_)
                                 .arg(haloStrength_)
                                 .arg(firstLineShift);

    auto it = haloPixmapCache_.constFind(cacheKey);
    if(it == haloPixmapCache_.cend()) {
        const int pixW = std::max(1, static_cast<int>(std::ceil(logicalBox.width() * dpr)));
        const int pixH = std::max(1, static_cast<int>(std::ceil(logicalBox.height() * dpr)));

        // Render glyphs into an alpha mask and apply a smooth 360-degree Gaussian-like blur
        // so light text remains cleanly separated even against pure white wallpapers.
        QImage alphaWide(pixW, pixH, QImage::Format_Alpha8);
        alphaWide.setDevicePixelRatio(dpr);
        alphaWide.fill(0);
        {
            QPainter mp(&alphaWide);
            mp.setRenderHint(QPainter::TextAntialiasing, true);
            mp.setFont(font);
            mp.setPen(Qt::white);
            mp.translate(-logicalBox.topLeft());
            for(const WrappedLine& line : lines) {
                mp.drawText(line.rect.adjusted(-1.0, 0.0, 1.0, 0.0), Qt::AlignCenter, line.text);
            }
        }
        // Reset DPR to 1.0 before physical-pixel box blur and DestinationIn compositing.
        alphaWide.setDevicePixelRatio(1.0);

        QImage alphaTight = alphaWide.copy();
        const int widePx = std::max(1, static_cast<int>(std::lround(haloRadius_ * 0.9 * dpr)));
        const int tightPx = std::max(1, static_cast<int>(std::lround(std::max(1.0, haloRadius_ * 0.34) * dpr)));
        boxBlurAlpha8(alphaWide, widePx);
        boxBlurAlpha8(alphaTight, tightPx);

        const double strength = static_cast<double>(haloStrength_) / 100.0;
        // Scale blur mask gain with user-configured strength (100% matches balanced default).
        auto boostMask = [](QImage& mask, double gain) {
            const int w = mask.width();
            const int h = mask.height();
            for(int y = 0; y < h; ++y) {
                uchar* row = mask.scanLine(y);
                for(int x = 0; x < w; ++x) {
                    if(row[x] > 0) {
                        row[x] = static_cast<uchar>(std::min(255, static_cast<int>(std::lround(row[x] * gain))));
                    }
                }
            }
        };
        boostMask(alphaWide, std::clamp(2.45 * strength, 0.0, 5.2));
        boostMask(alphaTight, std::clamp(2.05 * strength, 0.0, 4.6));

        QImage composed(pixW, pixH, QImage::Format_ARGB32_Premultiplied);
        composed.setDevicePixelRatio(dpr);
        composed.fill(Qt::transparent);
        {
            QPainter cp(&composed);
            cp.setRenderHint(QPainter::TextAntialiasing, true);

            const qreal baseAlpha = haloColor.alphaF();
            const qreal alphaBoost = static_cast<qreal>(std::clamp(strength, 0.0, 1.35));
            auto tintAndBlit = [&](const QImage& mask, qreal dyLogical, qreal alphaFactor) {
                QImage tinted(pixW, pixH, QImage::Format_ARGB32_Premultiplied);
                tinted.fill(Qt::transparent);
                QPainter tp(&tinted);
                QColor c = haloColor;
                c.setAlphaF(std::clamp(baseAlpha * alphaFactor * alphaBoost, 0.0, 1.0));
                tp.fillRect(tinted.rect(), c);
                tp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                tp.drawImage(0, 0, mask);
                tp.end();
                tinted.setDevicePixelRatio(dpr);
                cp.drawImage(QPointF(0.0, dyLogical), tinted);
            };

            const qreal wideDropY = std::clamp(haloRadius_ * 0.22, 0.4, 2.0);
            tintAndBlit(alphaWide, wideDropY, 0.92);
            tintAndBlit(alphaTight, 0.35, 1.0);

            cp.setFont(font);
            cp.setPen(textColor);
            cp.translate(-logicalBox.topLeft());
            for(const WrappedLine& line : lines) {
                cp.drawText(line.rect.adjusted(-1.0, 0.0, 1.0, 0.0), Qt::AlignCenter, line.text);
            }
        }

        if(haloPixmapCache_.size() >= 256) {
            haloPixmapCache_.clear();
        }
        it = haloPixmapCache_.insert(cacheKey, QPixmap::fromImage(composed));
    }

    painter->drawPixmap(logicalBox.topLeft(), it.value());
}

void DesktopItemDelegate::drawLabelWithBackdrop(
    QPainter* painter,
    const QVector<WrappedLine>& lines,
    const QFont& font) const {
    if(lines.isEmpty()) {
        return;
    }

    const QColor baseFg = theme_.labelColor.isValid() ? theme_.labelColor : QColor(Qt::white);
    const QColor baseShadow = theme_.labelShadowColor.isValid()
                                  ? theme_.labelShadowColor
                                  : QColor(0, 0, 0, 210);

    if(labelBackdropStyle_ == LabelBackdropStyle::Halo) {
        drawBlurredHaloText(painter, lines, font, baseFg, baseShadow);
        return;
    }

    const QPainterPath pillPath = buildMergedPillPath(lines, kPillPadX, kPillPadY, kPillRadius);
    QColor pillBg;
    QColor pillBorder;
    QColor textColor;
    QColor textShadow;

    if(labelBackdropStyle_ == LabelBackdropStyle::ThemePill) {
        // Frosted glass capsule matching Noctalia's active light/dark bar & dock surfaces.
        pillBg = theme_.surfaceColor;
        pillBg.setAlpha(theme_.isDark ? 178 : 206);
        pillBorder = theme_.isDark ? QColor(255, 255, 255, 48) : QColor(0, 0, 0, 28);
        textColor = theme_.onSurfaceColor;
        textShadow = theme_.isDark ? QColor(0, 0, 0, 120) : QColor(255, 255, 255, 110);
    }
    else {
        // ScrimPill (default): adaptive translucent contrast backdrop keeping labels
        // WCAG-AA legible even over pure #FFFFFF white while blending smoothly on dark wallpaper.
        const bool fgIsLight = ThemePaletteParser::relativeLuminance(baseFg) >= 0.42;
        if(fgIsLight) {
            pillBg = QColor(14, 17, 24, 148);
            pillBorder = QColor(255, 255, 255, 36);
            textColor = baseFg;
            textShadow = QColor(0, 0, 0, 165);
        }
        else {
            pillBg = QColor(246, 248, 252, 204);
            pillBorder = QColor(0, 0, 0, 32);
            textColor = baseFg;
            textShadow = QColor(255, 255, 255, 130);
        }
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);

    // Subtle lift shadow under the capsule for crisp separation on bright/noisy backgrounds.
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(0, 0, 0, labelBackdropStyle_ == LabelBackdropStyle::ThemePill && !theme_.isDark ? 24 : 36));
    painter->drawPath(pillPath.translated(0.0, 0.9));

    painter->setBrush(pillBg);
    painter->setPen(QPen(pillBorder, 0.75));
    painter->drawPath(pillPath);

    painter->setFont(font);
    if(textShadow.alpha() > 0) {
        painter->setPen(textShadow);
        for(const WrappedLine& line : lines) {
            painter->drawText(line.rect.adjusted(-1.0, 0.0, 1.0, 0.0).translated(0.0, 0.8), Qt::AlignCenter, line.text);
        }
    }
    painter->setPen(textColor);
    for(const WrappedLine& line : lines) {
        painter->drawText(line.rect.adjusted(-1.0, 0.0, 1.0, 0.0), Qt::AlignCenter, line.text);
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

    const QVector<QColor> tagColors = tagColorsForIndex(index);
    const ItemLayout layout = computeItemLayout(
        QRectF(opt.rect),
        opt.font,
        opt.text,
        static_cast<int>(tagColors.size()));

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

    // 2. Crisp HiDPI icon, thumbnail, or collapsed macOS Desktop Stack fan
    const bool isCollapsedStack = index.data(DesktopStackProxyModel::StackIsCollapsedRole).toBool();
    const QSize iconSz = iconSize().isValid() ? iconSize() : QSize(64, 64);
    const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    const QIcon::Mode iconMode = (opt.state & QStyle::State_Enabled) ? QIcon::Normal : QIcon::Disabled;

    if(isCollapsedStack) {
        const QVariantList previews = index.data(DesktopStackProxyModel::StackPreviewIconsRole).toList();
        const int stackCount = index.data(DesktopStackProxyModel::StackCountRole).toInt();
        drawCollapsedStackFan(painter, layout.iconRect, previews, opt.icon, dpr, iconMode);
        drawStackCountBadge(painter, layout.iconPlateRect, stackCount, isSelected);
    }
    else {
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
            const bool isOpaqueCard = candidateThumbnail
                                      && isOpaqueCardCached(
                                          pixmap,
                                          QString::fromStdString(fileInfo->name()),
                                          fileInfo->mtime(),
                                          fileInfo->size());
            if(isOpaqueCard) {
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
    }

    // 3. Filename label (skipped while inline editor covers it)
    if(!isEditing && !layout.lines.isEmpty()) {
        const QFont labelFont = effectiveLabelFont(opt.font);
        if(isSelected) {
            const QColor pillBg = isActive ? theme_.accentColor : theme_.inactivePillColor;
            const QColor pillFg = isActive ? theme_.onAccentColor : theme_.onInactivePillColor;
            drawSelectedPill(painter, layout.lines, pillBg);
            painter->setFont(labelFont);
            painter->setPen(pillFg);
            for(const WrappedLine& line : layout.lines) {
                painter->drawText(line.rect.adjusted(-1.0, 0.0, 1.0, 0.0), Qt::AlignCenter, line.text);
            }
        }
        else {
            drawLabelWithBackdrop(painter, layout.lines, labelFont);
        }
        if(!tagColors.isEmpty() && !layout.tagDotsRect.isEmpty()) {
            drawTagDots(painter, layout.tagDotsRect, tagColors, isSelected);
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
