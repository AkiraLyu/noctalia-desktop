/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "volumesource.h"
#include "widgettracker.h"

#include <cmath>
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

void testParseTomlAndNestedSettings() {
    const QString toml = QStringLiteral(R"(
[accessibility]
ui_scale = 1.25 # comment after scale

[desktop_widgets]
enabled = true
schema_version = 2
widget_order = [
  "clock-1",
  'note#2', # hash inside single quotes must survive
  "disabled-w"
]

[desktop_widgets.widget."clock-1"]
type = "clock"
output = "eDP-1"
cx = 200
cy = 150
box_width = 240
box_height = 120
enabled = true

[desktop_widgets.widget."clock-1".settings]
enabled = false # must NOT overwrite widget enabled flag
label = "Hello # world"

[desktop_widgets.widget.'note#2']
type = "label"
cx = 500
cy = 300
box_width = 0
box_height = 0
enabled = true

[desktop_widgets.widget.disabled-w]
type = "weather"
output = "eDP-1"
cx = 600
cy = 400
box_width = 200
box_height = 100
enabled = false

[desktop_widgets.widget.orphan-w]
type = "sticker"
output = "eDP-1"
cx = 800
cy = 400
box_width = 160
box_height = 160
enabled = true
)");

    const NoctaliaWidgetsDocument doc = WidgetLayoutParser::parseToml(toml);
    CHECK(doc.enabled.has_value() && *doc.enabled);
    CHECK(doc.uiScale.has_value() && std::abs(*doc.uiScale - 1.25) < 1e-6);
    CHECK(doc.hasWidgetOrder);
    CHECK(doc.widgetOrder.size() == 3);
    CHECK(doc.widgetOrder[0] == QLatin1String("clock-1"));
    CHECK(doc.widgetOrder[1] == QLatin1String("note#2"));
    CHECK(doc.widgetOrder[2] == QLatin1String("disabled-w"));

    // Primary output eDP-1: clock-1 (explicit output) + note#2 (empty output => primary).
    // disabled-w has enabled=false; orphan-w is absent from widget_order.
    const QVector<QRect> primaryRects = WidgetLayoutParser::computeOutputRects(
        doc, QStringLiteral("eDP-1"), true, QSize(1920, 1080), 0);
    CHECK(primaryRects.size() == 2);
    CHECK(primaryRects[0] == QRect(80, 90, 240, 120));
    // label default size: 180*1.25 = 225, 56*1.25 = 70 => centered at (500, 300)
    // floor(500 - 112.5) = 387, ceil(500 + 112.5) = 613 => width 226; top=265, height=70
    CHECK(primaryRects[1] == QRect(387, 265, 226, 70));

    // Secondary output HDMI-A-1: neither clock-1 nor note#2 belongs here.
    const QVector<QRect> secondaryRects = WidgetLayoutParser::computeOutputRects(
        doc, QStringLiteral("HDMI-A-1"), false, QSize(1920, 1080), 0);
    CHECK(secondaryRects.isEmpty());
}

void testMergeDocumentsAndEmptyOrder() {
    const NoctaliaWidgetsDocument base = WidgetLayoutParser::parseToml(QStringLiteral(R"(
[desktop_widgets]
enabled = true
widget_order = ["w1"]

[desktop_widgets.widget.w1]
type = "clock"
cx = 300
cy = 300
box_width = 200
box_height = 100
enabled = true
)"));

    const NoctaliaWidgetsDocument stateClear = WidgetLayoutParser::parseToml(QStringLiteral(R"(
[desktop_widgets]
widget_order = []
)"));

    const NoctaliaWidgetsDocument mergedEmpty = WidgetLayoutParser::mergeDocuments(base, stateClear);
    CHECK(mergedEmpty.hasWidgetOrder);
    CHECK(mergedEmpty.widgetOrder.isEmpty());
    CHECK(WidgetLayoutParser::computeOutputRects(
              mergedEmpty, QStringLiteral("eDP-1"), true, QSize(1920, 1080), 0)
              .isEmpty());

    const NoctaliaWidgetsDocument stateMove = WidgetLayoutParser::parseToml(QStringLiteral(R"(
[desktop_widgets.widget.w1]
type = "clock"
cx = 600
cy = 400
box_width = 200
box_height = 100
enabled = true
)"));

    const NoctaliaWidgetsDocument mergedMove = WidgetLayoutParser::mergeDocuments(base, stateMove);
    const QVector<QRect> moved = WidgetLayoutParser::computeOutputRects(
        mergedMove, QStringLiteral("eDP-1"), true, QSize(1920, 1080), 8);
    CHECK(moved.size() == 1);
    CHECK(moved[0] == QRect(492, 342, 216, 116));

    const NoctaliaWidgetsDocument stateDisabled = WidgetLayoutParser::parseToml(QStringLiteral(R"(
[desktop_widgets]
enabled = false
)"));
    const NoctaliaWidgetsDocument mergedOff = WidgetLayoutParser::mergeDocuments(base, stateDisabled);
    CHECK(WidgetLayoutParser::computeOutputRects(
              mergedOff, QStringLiteral("eDP-1"), true, QSize(1920, 1080), 0)
              .isEmpty());
}

void testPlacementRemapRotationAndClamp() {
    const NoctaliaWidgetsDocument doc = WidgetLayoutParser::parseToml(QStringLiteral(R"(
[desktop_widgets]
widget_order = ["scaled", "rotated", "clamped"]

[desktop_widgets.widget.scaled]
type = "weather"
cx = 500
cy = 250
box_width = 100
box_height = 50
placement_width = 1000
placement_height = 500
enabled = true

[desktop_widgets.widget.rotated]
type = "clock"
cx = 400
cy = 400
box_width = 200
box_height = 100
rotation = 1.5707963267948966
enabled = true

[desktop_widgets.widget.clamped]
type = "sticker"
cx = -500
cy = -500
box_width = 200
box_height = 100
enabled = true
)"));

    const QVector<QRect> rects = WidgetLayoutParser::computeOutputRects(
        doc, QStringLiteral("DP-1"), true, QSize(2000, 1000), 0);
    CHECK(rects.size() == 3);

    // Proportional remap: (500, 250) on 1000x500 -> (1000, 500) on 2000x1000; box stays 100x50.
    CHECK(rects[0] == QRect(950, 475, 100, 50));

    // 90-degree rotation swaps 200x100 -> 100x200 centered at (400, 400).
    CHECK(std::abs(rects[1].width() - 100) <= 2);
    CHECK(std::abs(rects[1].height() - 200) <= 2);
    CHECK(std::abs(rects[1].center().x() - 400) <= 1);
    CHECK(std::abs(rects[1].center().y() - 400) <= 1);

    // 50% visible clamp at top-left: cx=0, cy=0 -> clipped to [0..100, 0..50].
    CHECK(rects[2] == QRect(0, 0, 100, 50));
}

void testMapOutputRectsToSurface() {
    // Bottom dock reserves 52 px on a 1536x864 logical output -> surface is 1536x812 at (0, 0).
    // Noctalia widgets use exclusive_zone = -1 (1536x864 coords) and must keep exact y=377,
    // without rescaling or shifting up to y=351; overhanging widgets clip at y=812.
    const QVector<QRect> outputRects = {
        QRect(658, 377, 220, 110),
        QRect(100, 790, 200, 60),
        QRect(40, 820, 100, 40),
    };
    const QVector<QRect> bottomDock = WidgetLayoutParser::mapOutputRectsToSurface(
        outputRects, QPoint(0, 0), QSize(1536, 812));
    CHECK(bottomDock.size() == 2);
    CHECK(bottomDock[0] == QRect(658, 377, 220, 110));
    CHECK(bottomDock[1] == QRect(100, 790, 200, 22));

    // Top bar reserves 32 px -> surface starts at (0, 32) with size 1536x832.
    const QVector<QRect> topBar = WidgetLayoutParser::mapOutputRectsToSurface(
        {QRect(658, 377, 220, 110), QRect(10, 0, 100, 30)},
        QPoint(0, 32),
        QSize(1536, 832));
    CHECK(topBar.size() == 1);
    CHECK(topBar[0] == QRect(658, 345, 220, 110));
}

void testParseExclusionRectsSpec() {
    CHECK(WidgetLayoutParser::parseExclusionRectsSpec(QString()).isEmpty());
    CHECK(WidgetLayoutParser::parseExclusionRectsSpec(QStringLiteral("   ")).isEmpty());

    const QVector<QRect> parsed = WidgetLayoutParser::parseExclusionRectsSpec(
        QStringLiteral("10, 20, 300, 150; bad; 1,2,0,10; 1,2,10,-5; 400,500,120,80;"));
    CHECK(parsed.size() == 2);
    CHECK(parsed[0] == QRect(10, 20, 300, 150));
    CHECK(parsed[1] == QRect(400, 500, 120, 80));
}

void testVolumeClassifier() {
    VolumeDescriptor shadowed;
    shadowed.rootUri = QStringLiteral("file:///run/media/akira/USB");
    shadowed.localPath = QStringLiteral("/run/media/akira/USB");
    shadowed.uriScheme = QStringLiteral("file");
    shadowed.isNative = true;
    shadowed.isShadowed = true;
    CHECK(VolumeClassifier::classify(shadowed) == VolumeCategory::Ignored);

    const QStringList ignoredPaths = {
        QStringLiteral("/"),
        QStringLiteral("/boot"),
        QStringLiteral("/boot/efi"),
        QStringLiteral("/home"),
        QStringLiteral("/var"),
        QStringLiteral("/var/lib/docker"),
        QStringLiteral("/usr"),
        QStringLiteral("/tmp"),
        QStringLiteral("/opt"),
        QStringLiteral("/nix"),
        QStringLiteral("/proc/sys"),
        QStringLiteral("/sys/fs"),
        QStringLiteral("/dev/shm"),
        QStringLiteral("/run/lock"),
        QStringLiteral("/snap/core22/1")
    };
    for(const QString& p : ignoredPaths) {
        VolumeDescriptor sys;
        sys.rootUri = QStringLiteral("file://") + p;
        sys.localPath = p;
        sys.uriScheme = QStringLiteral("file");
        sys.isNative = true;
        CHECK(VolumeClassifier::classify(sys) == VolumeCategory::Ignored);
    }

    const QStringList virtualSchemes = {
        QStringLiteral("trash"),
        QStringLiteral("computer"),
        QStringLiteral("network"),
        QStringLiteral("recent"),
        QStringLiteral("burn"),
        QStringLiteral("search"),
        QStringLiteral("admin")
    };
    for(const QString& scheme : virtualSchemes) {
        VolumeDescriptor v;
        v.rootUri = scheme + QStringLiteral(":///");
        v.uriScheme = scheme;
        CHECK(VolumeClassifier::classify(v) == VolumeCategory::Ignored);
    }

    // Internal non-system partition (/data)
    VolumeDescriptor internal;
    internal.rootUri = QStringLiteral("file:///data");
    internal.localPath = QStringLiteral("/data");
    internal.uriScheme = QStringLiteral("file");
    internal.isNative = true;
    CHECK(VolumeClassifier::classify(internal) == VolumeCategory::InternalHardDisk);

    // External USB drive under /run/media
    VolumeDescriptor usb;
    usb.rootUri = QStringLiteral("file:///run/media/akira/BACKUP");
    usb.localPath = QStringLiteral("/run/media/akira/BACKUP");
    usb.uriScheme = QStringLiteral("file");
    usb.isNative = true;
    usb.isRemovable = true;
    CHECK(VolumeClassifier::classify(usb) == VolumeCategory::ExternalDisk);

    // Ejectable / removable media & MTP camera
    VolumeDescriptor optical;
    optical.rootUri = QStringLiteral("file:///run/media/akira/DVD");
    optical.localPath = QStringLiteral("/run/media/akira/DVD");
    optical.uriScheme = QStringLiteral("file");
    optical.isNative = true;
    optical.canEject = true;
    CHECK(VolumeClassifier::classify(optical) == VolumeCategory::RemovableMedia);

    VolumeDescriptor mtp;
    mtp.rootUri = QStringLiteral("mtp://Phone/");
    mtp.uriScheme = QStringLiteral("mtp");
    CHECK(VolumeClassifier::classify(mtp) == VolumeCategory::RemovableMedia);

    // Connected network servers (direct URI + GVFS FUSE mount)
    VolumeDescriptor smb;
    smb.rootUri = QStringLiteral("smb://nas.local/media/");
    smb.uriScheme = QStringLiteral("smb");
    CHECK(VolumeClassifier::classify(smb) == VolumeCategory::ConnectedServer);

    VolumeDescriptor gvfsSmb;
    gvfsSmb.rootUri = QStringLiteral("file:///run/user/1000/gvfs/smb-share:server=nas,share=media");
    gvfsSmb.localPath = QStringLiteral("/run/user/1000/gvfs/smb-share:server=nas,share=media");
    gvfsSmb.uriScheme = QStringLiteral("file");
    gvfsSmb.isNative = true;
    CHECK(VolumeClassifier::classify(gvfsSmb) == VolumeCategory::ConnectedServer);

    // Default filter hides internal hard disks, shows external/removable/servers.
    VolumeFilter defaultFilter;
    CHECK(!VolumeClassifier::shouldDisplay(VolumeCategory::InternalHardDisk, defaultFilter));
    CHECK(VolumeClassifier::shouldDisplay(VolumeCategory::ExternalDisk, defaultFilter));
    CHECK(VolumeClassifier::shouldDisplay(VolumeCategory::RemovableMedia, defaultFilter));
    CHECK(VolumeClassifier::shouldDisplay(VolumeCategory::ConnectedServer, defaultFilter));
    CHECK(!VolumeClassifier::shouldDisplay(VolumeCategory::Ignored, defaultFilter));

    defaultFilter.showHardDisks = true;
    CHECK(VolumeClassifier::shouldDisplay(VolumeCategory::InternalHardDisk, defaultFilter));

    // Deterministic volume shortcut naming.
    const QString fn1 = VolumeClassifier::shortcutFileNameForUri(QStringLiteral("file:///run/media/akira/USB"));
    const QString fn2 = VolumeClassifier::shortcutFileNameForUri(QStringLiteral("file:///run/media/akira/USB"));
    const QString fn3 = VolumeClassifier::shortcutFileNameForUri(QStringLiteral("smb://nas.local/share"));
    CHECK(fn1 == fn2);
    CHECK(fn1 != fn3);
    CHECK(VolumeClassifier::isVolumeShortcutFileName(fn1));
    CHECK(fn1.size() == QStringLiteral("noctalia-vol-").size() + 12 + QStringLiteral(".desktop").size());
    CHECK(!VolumeClassifier::isVolumeShortcutFileName(QStringLiteral("user-home.desktop")));
    CHECK(!VolumeClassifier::isVolumeShortcutFileName(QStringLiteral("noctalia-vol-foo.txt")));
}

} // namespace

int main() {
    testParseTomlAndNestedSettings();
    testMergeDocumentsAndEmptyOrder();
    testPlacementRemapRotationAndClamp();
    testMapOutputRectsToSurface();
    testParseExclusionRectsSpec();
    testVolumeClassifier();

    if(g_failures > 0) {
        std::cerr << g_failures << " test(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All widget_volume tests passed.\n";
    return EXIT_SUCCESS;
}
