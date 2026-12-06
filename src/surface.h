/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_SURFACE_H
#define NOCTALIA_DESKTOP_SURFACE_H

#include "settings.h"

#include <QMargins>
#include <QRect>
#include <QString>
#include <QVector>

#include <cstdint>
#include <functional>

class QAbstractScrollArea;
class QScreen;
class QWidget;
class QWindow;

namespace NoctaliaDesktop {

struct SurfaceConfig {
    SurfaceLayer layer = SurfaceLayer::Bottom;
    QString scope = QStringLiteral("noctalia-desktop");
    bool respectExclusiveZones = true;
    KeyboardFocusMode keyboardFocus = KeyboardFocusMode::OnDemand;
    QScreen* targetScreen = nullptr;
    QMargins margins;
};

class DesktopSurface {
public:
    static constexpr const char* kTransparentCanvasProperty = "_noctalia_transparent_canvas";

    static bool isWaylandSession();

    // Configures alpha-channel passthrough so underlying shell wallpapers remain visible
    // without triggering blur-behind or translucent background washes from QStyle plugins.
    static void prepareTransparentWidget(QWidget* root, QAbstractScrollArea* itemView);

    // Explicitly clears compositor blur/contrast hints (e.g. ext_background_effect_v1) on the window.
    static void disableBlurBehind(QWidget* widget);

    // Returns true when built with Wayland client + QtGuiPrivate support for wl_surface input regions.
    static bool supportsInputRegionPassthrough();

    // Subtracts surface-local holeRects from wl_surface's input region so pointer events
    // pass straight through to underlying interactive surfaces (e.g. Noctalia desktop widgets)
    // without clipping rendering. An empty holeRects list restores full-surface input.
    // Pass commitSurface = false during configure/resize before Qt attaches the next buffer
    // so the input region latches atomically with Qt's frame commit.
    static bool setInputHoleRects(
        QWidget* widget,
        const QVector<QRect>& holeRects,
        bool commitSurface = true);

    // Initializes wlr-layer-shell properties on a top-level desktop window under Wayland.
    static void configureWaylandLayer(QWidget* widget, const SurfaceConfig& config);

    // Updates mutable wlr-layer-shell properties when settings change at runtime.
    static void updateWaylandLayer(QWidget* widget, const SurfaceConfig& config);

    // Returns the latest Wayland seat input serial seen by window, or 0 outside Wayland / without KF6WindowSystem.
    static std::uint32_t lastInputSerial(QWindow* window);

    // Requests an xdg_activation_v1 startup token asynchronously on Wayland and invokes callback
    // exactly once (with an empty string if unavailable, off-Wayland, or timed out).
    static void requestActivationToken(
        QWindow* window,
        const QString& appId,
        std::function<void(const QString& token)> callback,
        std::uint32_t explicitSerial = 0,
        int timeoutMs = 150);
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_SURFACE_H
