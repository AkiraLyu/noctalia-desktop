/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "layoutengine.h"
#include "stackmodel.h"

#include <QDateTime>

#include <cstdlib>
#include <iostream>

using namespace NoctaliaDesktop;

namespace {

int g_failures = 0;

void check(bool cond, const char* expr, int line) {
    if(!cond) {
        std::cerr << "FAIL line " << line << ": " << expr << '\n';
        ++g_failures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

std::uint64_t epochForDate(int y, int m, int d) {
    return static_cast<std::uint64_t>(QDateTime(QDate(y, m, d), QTime(12, 0)).toSecsSinceEpoch());
}

void testKindClassificationAndStandaloneRules() {
    // Folders, volumes, and managed shortcuts must never be stacked.
    StackItemInput folder{"Projects", QStringLiteral("Projects"), QStringLiteral("inode/directory"), {}, 0, 0, true, false, false, false};
    CHECK(!StackClassifier::classifyItem(folder, StackGroupBy::Kind).stackable);

    StackItemInput vol{"noctalia-vol-1234567890ab.desktop", QStringLiteral("USB"), QStringLiteral("application/x-desktop"), {}, 0, 0, false, true, false, true};
    CHECK(!StackClassifier::classifyItem(vol, StackGroupBy::Kind).stackable);

    StackItemInput trash{"trash-can.desktop", QStringLiteral("Trash"), QStringLiteral("application/x-desktop"), {}, 0, 0, false, true, true, false};
    CHECK(!StackClassifier::classifyItem(trash, StackGroupBy::Kind).stackable);

    auto keyOf = [](const char* name, const char* mime = "", bool isDesktop = false) {
        StackItemInput in;
        in.fileName = name;
        in.displayName = QString::fromUtf8(name);
        in.mimeType = QString::fromUtf8(mime);
        in.isDesktopEntry = isDesktop;
        return StackClassifier::classifyItem(in, StackGroupBy::Kind).key;
    };

    CHECK(keyOf("photo.jpg", "image/jpeg") == QLatin1String("kind:images"));
    CHECK(keyOf("Screenshot_2026-12-06.png", "image/png") == QLatin1String("kind:screenshots"));
    CHECK(keyOf("截图_01.png", "image/png") == QLatin1String("kind:screenshots"));
    CHECK(keyOf("paper.pdf", "application/pdf") == QLatin1String("kind:pdf"));
    CHECK(keyOf("notes.md", "text/markdown") == QLatin1String("kind:documents"));
    CHECK(keyOf("progit.epub", "application/epub+zip") == QLatin1String("kind:documents"));
    CHECK(keyOf("budget.xlsx") == QLatin1String("kind:spreadsheets"));
    CHECK(keyOf("slides.pptx") == QLatin1String("kind:presentations"));
    CHECK(keyOf("clip.mkv", "video/x-matroska") == QLatin1String("kind:movies"));
    CHECK(keyOf("song.flac", "audio/flac") == QLatin1String("kind:audio"));
    CHECK(keyOf("backup.tar.zst") == QLatin1String("kind:archives"));
    CHECK(keyOf("main.cpp", "text/x-c++src") == QLatin1String("kind:developer"));
    CHECK(keyOf("steam.desktop", "application/x-desktop", true) == QLatin1String("kind:applications"));
    CHECK(keyOf("mystery.bin", "application/octet-stream") == QLatin1String("kind:other"));
}

void testBuildStacksSingletonAndOrder() {
    QVector<StackItemInput> items = {
        {"WorkDir", QStringLiteral("WorkDir"), QStringLiteral("inode/directory"), {}, 0, 0, true, false, false, false},
        {"steam.desktop", QStringLiteral("Steam"), QStringLiteral("application/x-desktop"), {}, 0, 0, false, true, false, false},
        {"alpha.pdf", QStringLiteral("alpha.pdf"), QStringLiteral("application/pdf"), {}, 0, 0, false, false, false, false},
        {"solo.txt", QStringLiteral("solo.txt"), QStringLiteral("text/plain"), {}, 0, 0, false, false, false, false},
        {"beta.pdf", QStringLiteral("beta.pdf"), QStringLiteral("application/pdf"), {}, 0, 0, false, false, false, false},
        {"gamma.pdf", QStringLiteral("gamma.pdf"), QStringLiteral("application/pdf"), {}, 0, 0, false, false, false, false},
        {"discord.desktop", QStringLiteral("Discord"), QStringLiteral("application/x-desktop"), {}, 0, 0, false, true, false, false},
    };

    const StackPlan plan = StackClassifier::buildStacks(items, StackGroupBy::Kind);
    // Only PDF (3 items) and Applications (2 items) form stacks; solo.txt and WorkDir stay standalone.
    CHECK(plan.groups.size() == 2);
    CHECK(plan.groups[0].key == QLatin1String("kind:pdf")); // rank 20 before applications rank 100
    CHECK(plan.groups[0].representativeFile == "alpha.pdf");
    CHECK(plan.groups[0].members.size() == 3);
    CHECK(plan.groups[0].members[1] == "beta.pdf");
    CHECK(plan.groups[0].members[2] == "gamma.pdf");

    CHECK(plan.groups[1].key == QLatin1String("kind:applications"));
    CHECK(plan.groups[1].representativeFile == "steam.desktop");
    CHECK(plan.groups[1].members.size() == 2);

    CHECK(!plan.fileToGroupKey.contains(QStringLiteral("solo.txt")));
    CHECK(!plan.fileToGroupKey.contains(QStringLiteral("WorkDir")));
    CHECK(plan.fileToGroupKey.value(QStringLiteral("beta.pdf")) == QLatin1String("kind:pdf"));
}

void testDateModifiedAndCreatedBuckets() {
    const QDate ref(2026, 12, 6);
    auto makeDated = [](const char* name, std::uint64_t mtime, std::uint64_t crtime = 0) {
        StackItemInput in;
        in.fileName = name;
        in.displayName = QString::fromUtf8(name);
        in.mtimeEpochSec = mtime;
        in.crtimeEpochSec = crtime;
        return in;
    };

    CHECK(StackClassifier::classifyItem(makeDated("a", epochForDate(2026, 12, 6)), StackGroupBy::DateModified, ref).key == QLatin1String("date:today"));
    CHECK(StackClassifier::classifyItem(makeDated("b", epochForDate(2026, 12, 5)), StackGroupBy::DateModified, ref).key == QLatin1String("date:yesterday"));
    CHECK(StackClassifier::classifyItem(makeDated("c", epochForDate(2026, 12, 1)), StackGroupBy::DateModified, ref).key == QLatin1String("date:prev7"));
    CHECK(StackClassifier::classifyItem(makeDated("d", epochForDate(2026, 11, 15)), StackGroupBy::DateModified, ref).key == QLatin1String("date:prev30"));
    CHECK(StackClassifier::classifyItem(makeDated("e", epochForDate(2026, 3, 10)), StackGroupBy::DateModified, ref).key == QLatin1String("date:this-year"));
    const StackBucketInfo oldBucket = StackClassifier::classifyItem(makeDated("f", epochForDate(2024, 8, 20)), StackGroupBy::DateModified, ref);
    CHECK(oldBucket.key == QLatin1String("date:year:2024"));
    CHECK(oldBucket.title == QLatin1String("2024"));

    // DateCreated uses crtime when available and falls back to mtime when crtime == 0.
    const StackItemInput withCr = makeDated("g", epochForDate(2026, 12, 6), epochForDate(2025, 1, 2));
    CHECK(StackClassifier::classifyItem(withCr, StackGroupBy::DateCreated, ref).key == QLatin1String("date:year:2025"));
    const StackItemInput noCr = makeDated("h", epochForDate(2026, 12, 5), 0);
    CHECK(StackClassifier::classifyItem(noCr, StackGroupBy::DateCreated, ref).key == QLatin1String("date:yesterday"));
}

void testTagsGroupingAndUntaggedSafety() {
    CHECK(StackClassifier::parseXdgTags(QStringLiteral(" Work , urgent, work , ")).size() == 2);

    // Zero tagged files => do not dump everything into one giant "No Tags" stack.
    QVector<StackItemInput> allUntagged = {
        {"a.txt", QStringLiteral("a.txt"), {}, {}, 0, 0, false, false, false, false},
        {"b.txt", QStringLiteral("b.txt"), {}, {}, 0, 0, false, false, false, false},
    };
    CHECK(StackClassifier::buildStacks(allUntagged, StackGroupBy::Tags).groups.isEmpty());

    // Once at least one file has tags, tagged groups + multi-item untagged group form cleanly.
    QVector<StackItemInput> mixed = {
        {"a.pdf", QStringLiteral("a.pdf"), {}, QStringLiteral("Research, ML"), 0, 0, false, false, false, false},
        {"b.pdf", QStringLiteral("b.pdf"), {}, QStringLiteral("research"), 0, 0, false, false, false, false},
        {"c.txt", QStringLiteral("c.txt"), {}, QString(), 0, 0, false, false, false, false},
        {"d.txt", QStringLiteral("d.txt"), {}, QString(), 0, 0, false, false, false, false},
        {"e.png", QStringLiteral("e.png"), {}, QStringLiteral("SoloTag"), 0, 0, false, false, false, false},
    };
    const StackPlan plan = StackClassifier::buildStacks(mixed, StackGroupBy::Tags);
    CHECK(plan.groups.size() == 2);
    CHECK(plan.groups[0].key == QLatin1String("tag:research"));
    CHECK(plan.groups[0].title == QLatin1String("Research"));
    CHECK(plan.groups[0].members.size() == 2);
    CHECK(plan.groups[1].key == QLatin1String("tag:__none__"));
    CHECK(plan.groups[1].members.size() == 2);
    CHECK(!plan.fileToGroupKey.contains(QStringLiteral("e.png")));
}

void testHeaderIdsEnumRoundTripsAndCleanUpLayout() {
    const std::string hdrId = StackClassifier::headerLayoutId(QStringLiteral("kind:pdf"));
    QString extracted;
    CHECK(StackClassifier::isHeaderLayoutId(hdrId, &extracted));
    CHECK(extracted == QLatin1String("kind:pdf"));
    CHECK(!StackClassifier::isHeaderLayoutId("regular.pdf"));

    CHECK(StackClassifier::stackGroupByFromString(QStringLiteral("date-modified")) == StackGroupBy::DateModified);
    CHECK(StackClassifier::stackGroupByFromString(QStringLiteral("date-created")) == StackGroupBy::DateCreated);
    CHECK(StackClassifier::stackGroupByFromString(QStringLiteral("tags")) == StackGroupBy::Tags);
    CHECK(StackClassifier::stackGroupByFromString(QStringLiteral("unknown")) == StackGroupBy::Kind);

    CHECK(StackClassifier::cleanUpCriterionFromString(QStringLiteral("name")) == CleanUpCriterion::Name);
    CHECK(StackClassifier::cleanUpCriterionFromString(QStringLiteral("kind")) == CleanUpCriterion::Kind);
    CHECK(StackClassifier::cleanUpCriterionFromString(QStringLiteral("date-modified")) == CleanUpCriterion::DateModified);
    CHECK(StackClassifier::cleanUpCriterionFromString(QStringLiteral("date-created")) == CleanUpCriterion::DateCreated);
    CHECK(StackClassifier::cleanUpCriterionFromString(QStringLiteral("size")) == CleanUpCriterion::Size);
    CHECK(!StackClassifier::cleanUpCriterionFromString(QStringLiteral("invalid")).has_value());

    // computeCleanUpPositions works even in ArrangeMode::Free and still avoids exclusion rects.
    LayoutConfig cfg;
    cfg.workArea = QRect(0, 0, 320, 220); // 3 cols x 2 rows of 100x100, spacing 10
    cfg.cellSize = QSize(100, 100);
    cfg.spacing = 10;
    cfg.anchor = LayoutAnchor::TopRight;
    cfg.arrangeMode = ArrangeMode::Free;
    cfg.exclusionRects = {QRect(230, 10, 60, 60)}; // block top-right (220, 0)

    const std::vector<LayoutItem> ordered = {
        {"first", 80},
        {"second", 80},
        {"third", 80}
    };
    const auto positions = IconLayoutEngine::computeCleanUpPositions(cfg, ordered);
    CHECK(positions.at("first") == QPoint(220, 110));
    CHECK(positions.at("second") == QPoint(110, 0));
    CHECK(positions.at("third") == QPoint(110, 110));
}

} // namespace

int main() {
    testKindClassificationAndStandaloneRules();
    testBuildStacksSingletonAndOrder();
    testDateModifiedAndCreatedBuckets();
    testTagsGroupingAndUntaggedSafety();
    testHeaderIdsEnumRoundTripsAndCleanUpLayout();

    if(g_failures > 0) {
        std::cerr << g_failures << " test(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All stacks tests passed.\n";
    return EXIT_SUCCESS;
}
