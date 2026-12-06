/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "layoutengine.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace NoctaliaDesktop {

namespace {
bool containsPoint(const std::vector<QPoint>& points, const QPoint& target) {
    return std::find(points.cbegin(), points.cend(), target) != points.cend();
}
} // namespace

bool IconLayoutEngine::isValidConfig(const LayoutConfig& cfg) {
    return !cfg.workArea.isEmpty() && cfg.cellSize.width() > 0 && cfg.cellSize.height() > 0;
}

int IconLayoutEngine::stepX(const LayoutConfig& cfg) {
    return std::max(1, cfg.cellSize.width() + std::max(0, cfg.spacing));
}

int IconLayoutEngine::stepY(const LayoutConfig& cfg) {
    return std::max(1, cfg.cellSize.height() + std::max(0, cfg.spacing));
}

int IconLayoutEngine::columnCount(const LayoutConfig& cfg) {
    if(!isValidConfig(cfg) || cfg.workArea.width() < cfg.cellSize.width()) {
        return 0;
    }
    const int spacing = std::max(0, cfg.spacing);
    return (cfg.workArea.width() + spacing) / stepX(cfg);
}

int IconLayoutEngine::rowCount(const LayoutConfig& cfg) {
    if(!isValidConfig(cfg) || cfg.workArea.height() < cfg.cellSize.height()) {
        return 0;
    }
    const int spacing = std::max(0, cfg.spacing);
    return (cfg.workArea.height() + spacing) / stepY(cfg);
}

QPoint IconLayoutEngine::originCellTopLeft(const LayoutConfig& cfg) {
    if(cfg.anchor == LayoutAnchor::TopRight) {
        const int x = std::max(cfg.workArea.left(), cfg.workArea.right() + 1 - cfg.cellSize.width());
        return QPoint(x, cfg.workArea.top());
    }
    return cfg.workArea.topLeft();
}

QPoint IconLayoutEngine::cellTopLeft(const LayoutConfig& cfg, int col, int row) {
    const QPoint origin = originCellTopLeft(cfg);
    const int sx = stepX(cfg);
    const int sy = stepY(cfg);
    const int x = (cfg.anchor == LayoutAnchor::TopRight)
                      ? (origin.x() - col * sx)
                      : (origin.x() + col * sx);
    const int y = origin.y() + row * sy;
    return QPoint(x, y);
}

bool IconLayoutEngine::cellFromPoint(const LayoutConfig& cfg, const QPoint& pos, int& col, int& row) {
    const int cols = columnCount(cfg);
    const int rows = rowCount(cfg);
    if(cols <= 0 || rows <= 0) {
        col = 0;
        row = 0;
        return false;
    }
    const QPoint origin = originCellTopLeft(cfg);
    const double sx = static_cast<double>(stepX(cfg));
    const double sy = static_cast<double>(stepY(cfg));
    const double rawCol = (cfg.anchor == LayoutAnchor::TopRight)
                              ? (origin.x() - pos.x()) / sx
                              : (pos.x() - origin.x()) / sx;
    const double rawRow = (pos.y() - origin.y()) / sy;

    col = std::clamp(static_cast<int>(std::lround(rawCol)), 0, cols - 1);
    row = std::clamp(static_cast<int>(std::lround(rawRow)), 0, rows - 1);
    return true;
}

bool IconLayoutEngine::isCellInsideWorkArea(const LayoutConfig& cfg, const QPoint& topLeft) {
    if(!isValidConfig(cfg)) {
        return false;
    }
    return topLeft.x() >= cfg.workArea.left()
           && topLeft.y() >= cfg.workArea.top()
           && topLeft.x() + cfg.cellSize.width() <= cfg.workArea.right() + 1
           && topLeft.y() + cfg.cellSize.height() <= cfg.workArea.bottom() + 1;
}

bool IconLayoutEngine::isCellBlocked(const LayoutConfig& cfg, const QPoint& topLeft) {
    if(cfg.exclusionRects.isEmpty()) {
        return false;
    }
    const QRect cellRect(topLeft, cfg.cellSize);
    for(const QRect& excluded : cfg.exclusionRects) {
        if(!excluded.isEmpty() && cellRect.intersects(excluded)) {
            return true;
        }
    }
    return false;
}

QPoint IconLayoutEngine::alignToGrid(const LayoutConfig& cfg, const QPoint& pos) {
    int col = 0;
    int row = 0;
    if(!cellFromPoint(cfg, pos, col, row)) {
        return originCellTopLeft(cfg);
    }
    return cellTopLeft(cfg, col, row);
}

QPoint IconLayoutEngine::clampFreePosition(const LayoutConfig& cfg, const QPoint& pos) {
    if(!isValidConfig(cfg)) {
        return pos;
    }
    const int maxX = std::max(cfg.workArea.left(), cfg.workArea.right() + 1 - cfg.cellSize.width());
    const int maxY = std::max(cfg.workArea.top(), cfg.workArea.bottom() + 1 - cfg.cellSize.height());
    return QPoint(std::clamp(pos.x(), cfg.workArea.left(), maxX),
                  std::clamp(pos.y(), cfg.workArea.top(), maxY));
}

QVector<QPoint> IconLayoutEngine::orderedCells(const LayoutConfig& cfg, bool skipBlocked) {
    QVector<QPoint> cells;
    const int cols = columnCount(cfg);
    const int rows = rowCount(cfg);
    if(cols <= 0 || rows <= 0) {
        return cells;
    }
    cells.reserve(cols * rows);
    for(int c = 0; c < cols; ++c) {
        for(int r = 0; r < rows; ++r) {
            const QPoint pt = cellTopLeft(cfg, c, r);
            if(!skipBlocked || !isCellBlocked(cfg, pt)) {
                cells.push_back(pt);
            }
        }
    }
    return cells;
}

std::unordered_map<std::string, QPoint> IconLayoutEngine::normalizeCustomPositions(
    const LayoutConfig& cfg,
    const std::unordered_map<std::string, QPoint>& stored,
    const std::function<bool(const std::string&)>& existsPredicate) {

    std::unordered_map<std::string, QPoint> normalized;
    if(!isValidConfig(cfg) || cfg.arrangeMode == ArrangeMode::KeepSorted) {
        return normalized;
    }

    // Sort keys deterministically so collision resolution never depends on hash iteration order.
    std::vector<std::string> names;
    names.reserve(stored.size());
    for(const auto& entry : stored) {
        if(!existsPredicate || existsPredicate(entry.first)) {
            names.push_back(entry.first);
        }
    }
    std::sort(names.begin(), names.end());

    if(cfg.arrangeMode == ArrangeMode::Free) {
        for(const std::string& name : names) {
            const QPoint raw = stored.at(name);
            normalized.emplace(name, clampFreePosition(cfg, raw));
        }
        return normalized;
    }

    const int cols = columnCount(cfg);
    const int rows = rowCount(cfg);
    if(cols <= 0 || rows <= 0) {
        return normalized;
    }

    std::vector<QPoint> used;
    used.reserve(names.size());

    for(const std::string& name : names) {
        const QPoint raw = stored.at(name);
        if(!isCellInsideWorkArea(cfg, raw)) {
            // Skip positions outside the active monitor area (e.g. saved at a higher resolution)
            // so the item falls back cleanly to automatic layout while remaining in storage.
            continue;
        }
        int col = 0;
        int row = 0;
        cellFromPoint(cfg, raw, col, row);

        bool placed = false;
        const int total = cols * rows;
        int linear = col * rows + row;
        for(int tried = 0; tried < total; ++tried) {
            const int curCol = linear / rows;
            const int curRow = linear % rows;
            const QPoint candidate = cellTopLeft(cfg, curCol, curRow);
            if(!isCellBlocked(cfg, candidate) && !containsPoint(used, candidate)) {
                normalized.emplace(name, candidate);
                used.push_back(candidate);
                placed = true;
                break;
            }
            linear = (linear + 1) % total;
        }
        Q_UNUSED(placed);
    }

    return normalized;
}

std::unordered_map<std::string, QPoint> IconLayoutEngine::computeLayout(
    const LayoutConfig& cfg,
    const std::vector<LayoutItem>& items,
    std::unordered_map<std::string, QPoint>& activeCustomPos,
    bool stickAutoPlaced) {

    std::unordered_map<std::string, QPoint> result;
    if(!isValidConfig(cfg) || items.empty()) {
        return result;
    }

    const bool useCustom = (cfg.arrangeMode != ArrangeMode::KeepSorted);
    const QVector<QPoint> slotsList = orderedCells(cfg, true);
    int nextSlotIdx = 0;

    auto isOccupiedByCustom = [&](const QPoint& candidate) -> bool {
        if(!useCustom) {
            return false;
        }
        const QRect candRect(candidate, cfg.cellSize);
        for(const auto& entry : activeCustomPos) {
            if(QRect(entry.second, cfg.cellSize).intersects(candRect)) {
                return true;
            }
        }
        return false;
    };

    int overflowIndex = 0;
    const int rows = std::max(1, rowCount(cfg));
    const int cols = std::max(1, columnCount(cfg));

    for(const LayoutItem& item : items) {
        if(useCustom) {
            auto it = activeCustomPos.find(item.name);
            if(it != activeCustomPos.cend()) {
                result.emplace(item.name, it->second);
                continue;
            }
        }

        QPoint chosen;
        bool foundInGrid = false;
        while(nextSlotIdx < slotsList.size()) {
            const QPoint candidate = slotsList.at(nextSlotIdx++);
            if(!isOccupiedByCustom(candidate)) {
                chosen = candidate;
                foundInGrid = true;
                break;
            }
        }

        if(!foundInGrid) {
            // All visible unblocked cells are occupied: spill gracefully beyond the last column.
            const int extraCol = cols + (overflowIndex / rows);
            const int extraRow = overflowIndex % rows;
            ++overflowIndex;
            chosen = cellTopLeft(cfg, extraCol, extraRow);
        }
        else if(stickAutoPlaced && useCustom) {
            activeCustomPos[item.name] = chosen;
        }

        result.emplace(item.name, chosen);
    }

    return result;
}

std::unordered_map<std::string, QPoint> IconLayoutEngine::computeCleanUpPositions(
    const LayoutConfig& cfg,
    const std::vector<LayoutItem>& orderedItems) {

    LayoutConfig gridCfg = cfg;
    gridCfg.arrangeMode = ArrangeMode::KeepSorted;
    std::unordered_map<std::string, QPoint> unusedCustom;
    return computeLayout(gridCfg, orderedItems, unusedCustom, false);
}

bool IconLayoutEngine::placeStickyItem(
    const LayoutConfig& cfg,
    const std::string& file,
    QPoint& pos,
    std::unordered_map<std::string, QPoint>& activeCustomPos,
    bool reachedLastCell,
    const std::set<std::string>& pinnedFiles,
    const std::set<std::string>& draggedFiles) {

    if(!isValidConfig(cfg) || cfg.arrangeMode == ArrangeMode::KeepSorted) {
        return reachedLastCell;
    }

    if(cfg.arrangeMode == ArrangeMode::Free) {
        pos = clampFreePosition(cfg, pos);
        activeCustomPos[file] = pos;
        return reachedLastCell;
    }

    const int maxDepth = std::max(1, columnCount(cfg) * rowCount(cfg) * 2);
    return placeStickyItemImpl(cfg, file, pos, activeCustomPos, reachedLastCell, pinnedFiles, draggedFiles, maxDepth);
}

bool IconLayoutEngine::placeStickyItemImpl(
    const LayoutConfig& cfg,
    const std::string& file,
    QPoint& pos,
    std::unordered_map<std::string, QPoint>& activeCustomPos,
    bool reachedLastCell,
    const std::set<std::string>& pinnedFiles,
    const std::set<std::string>& draggedFiles,
    int depth) {

    if(depth <= 0) {
        return reachedLastCell;
    }
    const int cols = columnCount(cfg);
    const int rows = rowCount(cfg);
    if(cols <= 0 || rows <= 0) {
        return reachedLastCell;
    }

    int col = 0;
    int row = 0;
    cellFromPoint(cfg, pos, col, row);
    pos = cellTopLeft(cfg, col, row);

    const bool blocked = isCellBlocked(cfg, pos);
    std::string occupant;
    bool skipPos = blocked;

    if(!skipPos) {
        for(const auto& entry : activeCustomPos) {
            if(entry.second == pos && entry.first != file) {
                occupant = entry.first;
                if(pinnedFiles.contains(occupant)) {
                    skipPos = true;
                }
                break;
            }
        }
    }

    if(!skipPos) {
        activeCustomPos[file] = pos;
    }

    if(!reachedLastCell && col == cols - 1 && row == rows - 1) {
        reachedLastCell = true;
    }

    int nextCol = col;
    int nextRow = row;
    if(reachedLastCell) {
        --nextRow;
        if(nextRow < 0) {
            --nextCol;
            nextRow = rows - 1;
        }
        if(nextCol < 0) {
            return reachedLastCell;
        }
    }
    else {
        ++nextRow;
        if(nextRow >= rows) {
            ++nextCol;
            nextRow = 0;
        }
        if(nextCol >= cols) {
            reachedLastCell = true;
            nextCol = cols - 1;
            nextRow = std::max(0, rows - 2);
        }
    }

    pos = cellTopLeft(cfg, nextCol, nextRow);

    if(skipPos) {
        reachedLastCell = placeStickyItemImpl(
            cfg, file, pos, activeCustomPos, reachedLastCell, pinnedFiles, draggedFiles, depth - 1);
    }
    else if(!occupant.empty() && !draggedFiles.contains(occupant)) {
        std::set<std::string> displacedPinned = pinnedFiles;
        displacedPinned.insert(file);
        QPoint displacedPos = pos;
        reachedLastCell = placeStickyItemImpl(
            cfg, occupant, displacedPos, activeCustomPos, reachedLastCell, displacedPinned, {}, depth - 1);
    }

    return reachedLastCell;
}

void IconLayoutEngine::raiseInZOrder(
    std::unordered_map<std::string, std::uint64_t>& zOrder,
    const std::vector<std::string>& movedFiles) {
    if(movedFiles.empty()) {
        return;
    }
    std::uint64_t maxZ = 0;
    for(const auto& entry : zOrder) {
        if(entry.second > maxZ) {
            maxZ = entry.second;
        }
    }
    for(const std::string& file : movedFiles) {
        if(file.empty()) {
            continue;
        }
        zOrder[file] = ++maxZ;
    }
}

void IconLayoutEngine::compactZOrder(std::unordered_map<std::string, std::uint64_t>& zOrder) {
    std::vector<std::pair<std::uint64_t, std::string>> ordered;
    ordered.reserve(zOrder.size());
    for(const auto& entry : zOrder) {
        if(!entry.first.empty() && entry.second > 0) {
            ordered.emplace_back(entry.second, entry.first);
        }
    }
    std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
        if(a.first != b.first) {
            return a.first < b.first;
        }
        return a.second < b.second;
    });
    zOrder.clear();
    zOrder.reserve(ordered.size());
    std::uint64_t rank = 0;
    for(const auto& entry : ordered) {
        zOrder.emplace(entry.second, ++rank);
    }
}

std::vector<int> IconLayoutEngine::computeVisualOrder(
    const std::vector<std::string>& rowNames,
    const std::unordered_map<std::string, std::uint64_t>& zOrder,
    const std::unordered_set<std::string>& selectedNames) {

    const int count = static_cast<int>(rowNames.size());
    std::vector<int> order;
    order.reserve(static_cast<size_t>(count));
    for(int r = 0; r < count; ++r) {
        order.push_back(r);
    }

    auto zOf = [&zOrder](const std::string& name) -> std::uint64_t {
        const auto it = zOrder.find(name);
        return (it != zOrder.cend()) ? it->second : 0;
    };

    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const std::string& na = rowNames[static_cast<size_t>(a)];
        const std::string& nb = rowNames[static_cast<size_t>(b)];
        const bool selA = selectedNames.contains(na);
        const bool selB = selectedNames.contains(nb);
        if(selA != selB) {
            return !selA; // Unselected drawn beneath selected so selected always floats on top.
        }
        const std::uint64_t za = zOf(na);
        const std::uint64_t zb = zOf(nb);
        if(za != zb) {
            return za < zb;
        }
        return a < b;
    });

    return order;
}

} // namespace NoctaliaDesktop
