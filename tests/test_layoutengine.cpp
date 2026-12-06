#include "layoutengine.h"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using NoctaliaDesktop::ArrangeMode;
using NoctaliaDesktop::IconLayoutEngine;
using NoctaliaDesktop::LayoutAnchor;
using NoctaliaDesktop::LayoutConfig;
using NoctaliaDesktop::LayoutItem;

namespace {

int g_failures = 0;

void expect(bool cond, const char* expr, int line) {
    if(!cond) {
        std::cerr << "FAIL at line " << line << ": " << expr << '\n';
        ++g_failures;
    }
}

#define EXPECT(cond) expect((cond), #cond, __LINE__)

void testTopRightMacOSFlow() {
    LayoutConfig cfg;
    cfg.workArea = QRect(0, 0, 320, 220); // fits 3 cols x 2 rows of 100x100 with spacing 10
    cfg.cellSize = QSize(100, 100);
    cfg.spacing = 10;
    cfg.anchor = LayoutAnchor::TopRight;
    cfg.arrangeMode = ArrangeMode::SnapToGrid;

    EXPECT(IconLayoutEngine::columnCount(cfg) == 3);
    EXPECT(IconLayoutEngine::rowCount(cfg) == 2);
    EXPECT(IconLayoutEngine::originCellTopLeft(cfg) == QPoint(220, 0));

    std::vector<LayoutItem> items = {{"a", 80}, {"b", 80}, {"c", 80}, {"d", 80}};
    std::unordered_map<std::string, QPoint> custom;
    const auto placed = IconLayoutEngine::computeLayout(cfg, items, custom, false);

    EXPECT(placed.at("a") == QPoint(220, 0));   // col 0, row 0 (top-right)
    EXPECT(placed.at("b") == QPoint(220, 110)); // col 0, row 1
    EXPECT(placed.at("c") == QPoint(110, 0));   // col 1, row 0 (steps left)
    EXPECT(placed.at("d") == QPoint(110, 110)); // col 1, row 1
}

void testTopLeftFlow() {
    LayoutConfig cfg;
    cfg.workArea = QRect(10, 20, 320, 220);
    cfg.cellSize = QSize(100, 100);
    cfg.spacing = 10;
    cfg.anchor = LayoutAnchor::TopLeft;
    cfg.arrangeMode = ArrangeMode::SnapToGrid;

    std::vector<LayoutItem> items = {{"a", 80}, {"b", 80}, {"c", 80}};
    std::unordered_map<std::string, QPoint> custom;
    const auto placed = IconLayoutEngine::computeLayout(cfg, items, custom, false);

    EXPECT(placed.at("a") == QPoint(10, 20));
    EXPECT(placed.at("b") == QPoint(10, 130));
    EXPECT(placed.at("c") == QPoint(120, 20));
}

void testExclusionRectsAvoidNoctaliaWidgets() {
    LayoutConfig cfg;
    cfg.workArea = QRect(0, 0, 320, 220);
    cfg.cellSize = QSize(100, 100);
    cfg.spacing = 10;
    cfg.anchor = LayoutAnchor::TopRight;
    cfg.arrangeMode = ArrangeMode::SnapToGrid;
    // Block top-right cell (220, 0, 100, 100) with a mock desktop widget.
    cfg.exclusionRects = {QRect(230, 10, 80, 60)};

    std::vector<LayoutItem> items = {{"a", 80}, {"b", 80}};
    std::unordered_map<std::string, QPoint> custom;
    const auto placed = IconLayoutEngine::computeLayout(cfg, items, custom, false);

    EXPECT(placed.at("a") == QPoint(220, 110));
    EXPECT(placed.at("b") == QPoint(110, 0));
}

void testNearestCellSnapping() {
    LayoutConfig cfg;
    cfg.workArea = QRect(0, 0, 320, 220);
    cfg.cellSize = QSize(100, 100);
    cfg.spacing = 10;
    cfg.anchor = LayoutAnchor::TopRight;
    cfg.arrangeMode = ArrangeMode::SnapToGrid;

    // Close to col 1 (x=110), row 1 (y=110) rather than truncating to col 0.
    EXPECT(IconLayoutEngine::alignToGrid(cfg, QPoint(130, 95)) == QPoint(110, 110));
    // Out-of-bounds clamp stays inside grid.
    EXPECT(IconLayoutEngine::alignToGrid(cfg, QPoint(-500, 999)) == QPoint(0, 110));
}

void testNormalizeModesAndCollisions() {
    LayoutConfig cfg;
    cfg.workArea = QRect(0, 0, 210, 210); // 2 cols x 2 rows of 100x100, spacing 10
    cfg.cellSize = QSize(100, 100);
    cfg.spacing = 10;
    cfg.anchor = LayoutAnchor::TopRight;
    cfg.arrangeMode = ArrangeMode::SnapToGrid;

    std::unordered_map<std::string, QPoint> stored = {
        {"alpha", QPoint(110, 0)},
        {"beta", QPoint(110, 0)},      // collides with alpha
        {"gone", QPoint(0, 0)},        // removed file
        {"offscreen", QPoint(500, 0)}  // saved on a larger monitor
    };
    auto exists = [](const std::string& name) { return name != "gone"; };

    const auto norm = IconLayoutEngine::normalizeCustomPositions(cfg, stored, exists);
    EXPECT(norm.size() == 2);
    EXPECT(norm.at("alpha") == QPoint(110, 0));
    EXPECT(norm.at("beta") == QPoint(110, 110));
    EXPECT(!norm.contains("gone"));
    EXPECT(!norm.contains("offscreen"));

    cfg.arrangeMode = ArrangeMode::KeepSorted;
    EXPECT(IconLayoutEngine::normalizeCustomPositions(cfg, stored, exists).empty());

    cfg.arrangeMode = ArrangeMode::Free;
    const auto freeNorm = IconLayoutEngine::normalizeCustomPositions(cfg, {{"p", QPoint(150, -30)}}, exists);
    EXPECT(freeNorm.at("p") == QPoint(110, 0));
}

void testStickyDisplacementAndPinnedBoundary() {
    LayoutConfig cfg;
    cfg.workArea = QRect(0, 0, 210, 210); // 2 cols x 2 rows
    cfg.cellSize = QSize(100, 100);
    cfg.spacing = 10;
    cfg.anchor = LayoutAnchor::TopRight;
    cfg.arrangeMode = ArrangeMode::SnapToGrid;

    // Cell order: (110,0) -> (110,110) -> (0,0) -> (0,110)
    // Put pinned trash at last cell (0,110) and existing item "old" at (0,0).
    // Drop "new" onto (0,0): "new" must stay at (0,0), "trash" stays at (0,110),
    // and "old" must reverse past "new" to (110,110) without kicking "new" out.
    std::unordered_map<std::string, QPoint> active = {
        {"trash", QPoint(0, 110)},
        {"old", QPoint(0, 0)}
    };
    QPoint dropPos(0, 0);
    const std::set<std::string> pinned = {"trash"};

    IconLayoutEngine::placeStickyItem(cfg, "new", dropPos, active, false, pinned);

    EXPECT(active.at("trash") == QPoint(0, 110));
    EXPECT(active.at("new") == QPoint(0, 0));
    EXPECT(active.at("old") == QPoint(110, 110));
}

void testOverflowSpillsGracefully() {
    LayoutConfig cfg;
    cfg.workArea = QRect(0, 0, 100, 100); // 1x1 grid
    cfg.cellSize = QSize(100, 100);
    cfg.spacing = 10;
    cfg.anchor = LayoutAnchor::TopRight;
    cfg.arrangeMode = ArrangeMode::SnapToGrid;

    std::vector<LayoutItem> items = {{"a", 80}, {"b", 80}};
    std::unordered_map<std::string, QPoint> custom;
    const auto placed = IconLayoutEngine::computeLayout(cfg, items, custom, true);

    EXPECT(placed.at("a") == QPoint(0, 0));
    EXPECT(placed.at("b") == QPoint(-110, 0));
    EXPECT(custom.contains("a"));
    EXPECT(!custom.contains("b")); // overflow items are not pinned
}

void testFreePlacementZOrderAndSelectionRaise() {
    const std::vector<std::string> rows = {"a", "b", "c"};
    std::unordered_map<std::string, std::uint64_t> zOrder;
    std::unordered_set<std::string> selected;

    // Default order matches model row order (0, 1, 2).
    auto order = IconLayoutEngine::computeVisualOrder(rows, zOrder, selected);
    EXPECT((order == std::vector<int>{0, 1, 2}));

    // Dragging "a" (row 0) moves it above "b" and "c".
    IconLayoutEngine::raiseInZOrder(zOrder, {"a"});
    order = IconLayoutEngine::computeVisualOrder(rows, zOrder, selected);
    EXPECT((order == std::vector<int>{1, 2, 0}));

    // Dragging "b" (row 1) later moves "b" above "a".
    IconLayoutEngine::raiseInZOrder(zOrder, {"b"});
    order = IconLayoutEngine::computeVisualOrder(rows, zOrder, selected);
    EXPECT((order == std::vector<int>{2, 0, 1}));

    // Selecting "c" (bottom row 2) immediately floats it on top without mutating base zOrder.
    const auto savedZ = zOrder;
    selected.insert("c");
    order = IconLayoutEngine::computeVisualOrder(rows, zOrder, selected);
    EXPECT((order == std::vector<int>{0, 1, 2}));
    EXPECT(zOrder == savedZ);

    // Multi-selecting "c" (z=0) and "b" (z=2) puts both above unselected "a" (z=1), keeping "c" under "b".
    selected.insert("b");
    order = IconLayoutEngine::computeVisualOrder(rows, zOrder, selected);
    EXPECT((order == std::vector<int>{0, 2, 1}));

    // Clearing selection immediately restores original base z-order ("c" < "a" < "b").
    selected.clear();
    order = IconLayoutEngine::computeVisualOrder(rows, zOrder, selected);
    EXPECT((order == std::vector<int>{2, 0, 1}));

    // Compacting sparse z values preserves strict relative ordering and drops zeros.
    std::unordered_map<std::string, std::uint64_t> sparse = {
        {"zero", 0},
        {"low", 10},
        {"mid", 500},
        {"high", 9999}
    };
    IconLayoutEngine::compactZOrder(sparse);
    EXPECT(!sparse.contains("zero"));
    EXPECT(sparse.at("low") == 1);
    EXPECT(sparse.at("mid") == 2);
    EXPECT(sparse.at("high") == 3);
}

} // namespace

int main() {
    testTopRightMacOSFlow();
    testTopLeftFlow();
    testExclusionRectsAvoidNoctaliaWidgets();
    testNearestCellSnapping();
    testNormalizeModesAndCollisions();
    testStickyDisplacementAndPinnedBoundary();
    testOverflowSpillsGracefully();
    testFreePlacementZOrderAndSelectionRaise();

    if(g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All IconLayoutEngine tests passed.\n";
    return EXIT_SUCCESS;
}
