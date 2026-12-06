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

#include <QPersistentModelIndex>
#include <QPoint>
#include <QRectF>
#include <QSize>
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

    void setShowUntrustedBadge(bool show);
    bool showUntrustedBadge() const { return showUntrustedBadge_; }

    void setShowSymlinkBadge(bool show);
    bool showSymlinkBadge() const { return showSymlinkBadge_; }

    void setDimHiddenFiles(bool dim);
    bool dimHiddenFiles() const { return dimHiddenFiles_; }

    // Computes canonical cell grid size based on iconSize, font, margins, and maxTextLines.
    QSize computeCellSize(const QFont& font) const;

    // Exact hit-test against the rendered filename label box (used for delayed click-to-rename).
    QRectF labelBoundingRect(const QRect& visualRect, const QFont& font, const QModelIndex& index) const;
    bool isPointOnLabel(const QRect& visualRect, const QFont& font, const QModelIndex& index, const QPoint& pos) const;

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void setEditorData(QWidget* editor, const QModelIndex& index) const override;
    void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void destroyEditor(QWidget* editor, const QModelIndex& index) const override;

private:
    struct WrappedLine {
        QString text;
        QRectF rect;
    };

    struct ItemLayout {
        QRectF iconPlateRect;
        QRectF iconRect;
        QRectF textAreaRect;
        QVector<WrappedLine> lines;
        QRectF textUnionRect;
        qreal plateRadius = 10.0;
    };

    ItemLayout computeItemLayout(const QRectF& cellRect, const QFont& font, const QString& text) const;
    void drawSymlinkBadge(QPainter* painter, const QRectF& iconRect) const;
    void drawUntrustedBadge(QPainter* painter, const QRectF& iconRect) const;
    void drawSelectedPill(QPainter* painter, const QVector<WrappedLine>& lines, const QColor& fillColor) const;
    void drawShadowedText(QPainter* painter, const QVector<WrappedLine>& lines, const QFont& font) const;

    DesktopTheme theme_;
    int maxTextLines_;
    bool showUntrustedBadge_;
    bool showSymlinkBadge_;
    bool dimHiddenFiles_;
    mutable QPersistentModelIndex editingIndex_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_DESKTOPITEMDELEGATE_H
