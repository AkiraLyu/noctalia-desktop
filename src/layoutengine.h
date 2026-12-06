/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_LAYOUTENGINE_H
#define NOCTALIA_DESKTOP_LAYOUTENGINE_H

#include <QPoint>
#include <QRect>
#include <QSize>
#include <QVector>

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace NoctaliaDesktop {

enum class LayoutAnchor {
    TopRight, // macOS default: columns fill top-to-bottom from right to left
    TopLeft   // Classic desktop: columns fill top-to-bottom from left to right
};

enum class ArrangeMode {
    SnapToGrid, // Icons can be dragged anywhere and snap to grid slots
    KeepSorted, // Icons always auto-flow strictly in model sort order
    Free        // Icons keep pixel-accurate positions clamped inside workArea
};

struct LayoutConfig {
    QRect workArea;
    QSize cellSize;
    int spacing = 0;
    LayoutAnchor anchor = LayoutAnchor::TopRight;
    ArrangeMode arrangeMode = ArrangeMode::SnapToGrid;
    QVector<QRect> exclusionRects; // Reserved zones (e.g. Noctalia desktop widgets)
};

struct LayoutItem {
    std::string name;
    int visualWidth = 0;
};

class IconLayoutEngine {
public:
    static int stepX(const LayoutConfig& cfg);
    static int stepY(const LayoutConfig& cfg);
    static int columnCount(const LayoutConfig& cfg);
    static int rowCount(const LayoutConfig& cfg);

    static QPoint originCellTopLeft(const LayoutConfig& cfg);
    static QPoint cellTopLeft(const LayoutConfig& cfg, int col, int row);
    static bool cellFromPoint(const LayoutConfig& cfg, const QPoint& pos, int& col, int& row);

    static bool isCellInsideWorkArea(const LayoutConfig& cfg, const QPoint& topLeft);
    static bool isCellBlocked(const LayoutConfig& cfg, const QPoint& topLeft);

    static QPoint alignToGrid(const LayoutConfig& cfg, const QPoint& pos);
    static QPoint clampFreePosition(const LayoutConfig& cfg, const QPoint& pos);

    // Ordered grid cell top-left coordinates in visual reading order for the active anchor.
    static QVector<QPoint> orderedCells(const LayoutConfig& cfg, bool skipBlocked = true);

    static std::unordered_map<std::string, QPoint> normalizeCustomPositions(
        const LayoutConfig& cfg,
        const std::unordered_map<std::string, QPoint>& stored,
        const std::function<bool(const std::string&)>& existsPredicate);

    // Returns cell top-left positions (not yet horizontally centered for individual item widths).
    static std::unordered_map<std::string, QPoint> computeLayout(
        const LayoutConfig& cfg,
        const std::vector<LayoutItem>& items,
        std::unordered_map<std::string, QPoint>& activeCustomPos,
        bool stickAutoPlaced);

    // Assigns items sequentially into unblocked grid slots for one-shot "Clean Up By" actions.
    // Works regardless of whether cfg.arrangeMode is SnapToGrid or Free.
    static std::unordered_map<std::string, QPoint> computeCleanUpPositions(
        const LayoutConfig& cfg,
        const std::vector<LayoutItem>& orderedItems);

    // Places a dropped/moved item and pushes displaced sticky items along the anchor flow.
    static bool placeStickyItem(
        const LayoutConfig& cfg,
        const std::string& file,
        QPoint& pos,
        std::unordered_map<std::string, QPoint>& activeCustomPos,
        bool reachedLastCell,
        const std::set<std::string>& pinnedFiles,
        const std::set<std::string>& draggedFiles = {});

    // Raises movedFiles to the top of zOrder (in order; last entry sits highest).
    static void raiseInZOrder(
        std::unordered_map<std::string, std::uint64_t>& zOrder,
        const std::vector<std::string>& movedFiles);

    // Re-indexes positive zOrder entries densely to 1..N while keeping strict relative order.
    static void compactZOrder(std::unordered_map<std::string, std::uint64_t>& zOrder);

    // Returns row indices sorted back-to-front (paint order) for Free Placement stacking:
    // unselected items first (ascending zOrder, then row), followed by selected items
    // (ascending zOrder, then row). Iterate in reverse for top-to-bottom hit-testing.
    static std::vector<int> computeVisualOrder(
        const std::vector<std::string>& rowNames,
        const std::unordered_map<std::string, std::uint64_t>& zOrder,
        const std::unordered_set<std::string>& selectedNames);

private:
    static bool isValidConfig(const LayoutConfig& cfg);
    static bool placeStickyItemImpl(
        const LayoutConfig& cfg,
        const std::string& file,
        QPoint& pos,
        std::unordered_map<std::string, QPoint>& activeCustomPos,
        bool reachedLastCell,
        const std::set<std::string>& pinnedFiles,
        const std::set<std::string>& draggedFiles,
        int depth);
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_LAYOUTENGINE_H
