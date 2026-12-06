/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_DESKTOPITEMDELEGATE_H
#define NOCTALIA_DESKTOP_DESKTOPITEMDELEGATE_H

#include "thememanager.h"

#include <QHash>
#include <QPersistentModelIndex>
#include <QPoint>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <libfm-qt6/folderitemdelegate.h>

class QAbstractItemView;

namespace NoctaliaDesktop {

// macOS Finder-inspired desktop icon delegate inheriting Fm::FolderItemDelegate
// so internal libfm-qt6 FolderView static_casts remain ABI-safe.
class DesktopItemDelegate : public Fm::FolderItemDelegate {
    Q_OBJECT
public:
    explicit DesktopItemDelegate(QAbstractItemView* view, QObject* parent = nullptr);
    ~DesktopItemDelegate() override;

    void setTheme(const DesktopTheme& theme);
    const DesktopTheme& theme() const { return theme_; }

    void setMaxTextLines(int lines);
    int maxTextLines() const { return maxTextLines_; }

    void setLabelBackdropStyle(LabelBackdropStyle style);
    LabelBackdropStyle labelBackdropStyle() const { return labelBackdropStyle_; }

    void setHaloRadius(int radiusPx);
    int haloRadius() const { return haloRadius_; }

    void setHaloStrength(int strengthPercent);
    int haloStrength() const { return haloStrength_; }

    void setShowUntrustedBadge(bool show);
    bool showUntrustedBadge() const { return showUntrustedBadge_; }

    void setShowSymlinkBadge(bool show);
    bool showSymlinkBadge() const { return showSymlinkBadge_; }

    void setShowTagDots(bool show);
    bool showTagDots() const { return showTagDots_; }

    void setDimHiddenFiles(bool dim);
    bool dimHiddenFiles() const { return dimHiddenFiles_; }

    // Clears cached thumbnail opacity flags, tight hit bounds, halo pixmaps, and tag colors.
    void invalidateIconCaches();
    void invalidateIconCacheForFile(const QString& fileName);
    void invalidateTagCacheForFile(const QString& fileName);

    // Draws a compact rounded pill badge showing a multi-item count (stacks & multi-icon drag).
    void drawCountBadge(QPainter* painter, const QRectF& plateRect, int count, bool selected) const;

    // Computes canonical cell grid size based on iconSize, font, margins, and maxTextLines.
    QSize computeCellSize(const QFont& font) const;

    // Exact hit-test against the rendered filename label box (used for delayed click-to-rename).
    QRectF labelBoundingRect(const QRect& visualRect, const QFont& font, const QModelIndex& index) const;
    bool isPointOnLabel(const QRect& visualRect, const QFont& font, const QModelIndex& index, const QPoint& pos) const;

    // Visual hit-testing for overlapping Free Placement icons:
    // strictPass=true checks the tight non-transparent icon bounds + individual label line pills
    // so partially exposed icons beneath transparent margins stay clickable;
    // strictPass=false widens to the full rounded icon backing plate & narrow icon-label seam.
    bool isPointOnItem(
        const QRect& visualRect,
        const QFont& font,
        const QModelIndex& index,
        const QPoint& pos,
        bool strictPass = true) const;
    bool intersectsMarquee(
        const QRect& visualRect,
        const QFont& font,
        const QModelIndex& index,
        const QRect& marqueeRect) const;

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    // Draws the clickable macOS-style collapse header card in the reserved slot of an expanded stack.
    void paintExpandedStackHeader(
        QPainter* painter,
        const QRect& cellRect,
        const QFont& font,
        const QString& title,
        int count,
        bool hovered) const;

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void setEditorData(QWidget* editor, const QModelIndex& index) const override;
    void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void destroyEditor(QWidget* editor, const QModelIndex& index) const override;

private:
    struct WrappedLine {
        QString text;
        QRectF rect;
        QRectF pillRect;
    };

    struct ItemLayout {
        QRectF iconPlateRect;
        QRectF iconRect;
        QRectF textAreaRect;
        QRectF tagDotsRect;
        QVector<WrappedLine> lines;
        QRectF textUnionRect;
        qreal plateRadius = 10.0;
    };

    ItemLayout computeItemLayout(
        const QRectF& cellRect,
        const QFont& font,
        const QString& text,
        int tagDotCount = 0) const;
    QVector<QColor> tagColorsForIndex(const QModelIndex& index) const;
    void drawTagDots(
        QPainter* painter,
        const QRectF& tagDotsRect,
        const QVector<QColor>& colors,
        bool selected) const;
    void computeIconRects(const QRectF& cellRect, QRectF& iconPlateRect, QRectF& iconRect, qreal& textTop) const;
    QRectF computeTightIconRect(const QRectF& iconRect, const QModelIndex& index) const;
    bool isOpaqueCardCached(const QPixmap& pixmap, const QString& fileKey, quint64 mtime, quint64 fileSize) const;
    void ensureCacheIconSize(const QSize& iconSz) const;
    void drawSymlinkBadge(QPainter* painter, const QRectF& iconRect) const;
    void drawUntrustedBadge(QPainter* painter, const QRectF& iconRect) const;
    void drawStackCountBadge(QPainter* painter, const QRectF& plateRect, int count, bool selected) const;
    void drawCollapsedStackFan(
        QPainter* painter,
        const QRectF& iconRect,
        const QVariantList& previewIcons,
        const QIcon& fallbackIcon,
        qreal dpr,
        QIcon::Mode iconMode) const;
    static QFont effectiveLabelFont(const QFont& baseFont);
    static QPainterPath buildMergedPillPath(const QVector<WrappedLine>& lines, qreal padX, qreal padY, qreal radius);
    void drawSelectedPill(QPainter* painter, const QVector<WrappedLine>& lines, const QColor& fillColor) const;
    void drawLabelWithBackdrop(QPainter* painter, const QVector<WrappedLine>& lines, const QFont& font) const;
    void drawBlurredHaloText(
        QPainter* painter,
        const QVector<WrappedLine>& lines,
        const QFont& font,
        const QColor& textColor,
        const QColor& haloColor) const;

    struct CachedTightBounds {
        quint64 mtime = 0;
        quint64 fileSize = 0;
        QRectF relRect; // Relative to iconRect.topLeft()
    };

    struct CachedOpaqueFlag {
        quint64 mtime = 0;
        quint64 fileSize = 0;
        QSize pixmapSize;
        bool opaque = false;
    };

    struct CachedTagColors {
        quint64 mtime = 0;
        quint64 ctime = 0;
        QVector<QColor> colors;
    };

    DesktopTheme theme_;
    int maxTextLines_;
    LabelBackdropStyle labelBackdropStyle_;
    int haloRadius_;
    int haloStrength_;
    bool showUntrustedBadge_;
    bool showSymlinkBadge_;
    bool showTagDots_;
    bool dimHiddenFiles_;
    mutable QPersistentModelIndex editingIndex_;
    mutable QSize cachedIconSize_;
    mutable QHash<QString, CachedTightBounds> tightBoundsByFile_;
    mutable QHash<qint64, QRectF> tightBoundsByKey_;
    mutable QHash<QString, CachedOpaqueFlag> opaqueByFile_;
    mutable QHash<qint64, bool> opaqueByKey_;
    mutable QHash<QString, CachedTagColors> tagColorsByFile_;
    mutable QHash<QString, QPixmap> haloPixmapCache_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_DESKTOPITEMDELEGATE_H
