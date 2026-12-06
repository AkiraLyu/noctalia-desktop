/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "surface.h"

#include <QAbstractScrollArea>
#include <QGuiApplication>
#include <QPalette>
#include <QScreen>
#include <QStyle>
#include <QVariant>
#include <QWidget>
#include <QWindow>

#include <LayerShellQt/window.h>

#ifdef NOCTALIA_DESKTOP_HAS_KWINDOWSYSTEM
#include <KWindowEffects>
#endif

namespace NoctaliaDesktop {

namespace {

LayerShellQt::Window::Layer toLayerShellLayer(SurfaceLayer layer) {
    return (layer == SurfaceLayer::Background)
               ? LayerShellQt::Window::LayerBackground
               : LayerShellQt::Window::LayerBottom;
}

LayerShellQt::Window::KeyboardInteractivity toKeyboardInteractivity(KeyboardFocusMode mode) {
    return (mode == KeyboardFocusMode::None)
               ? LayerShellQt::Window::KeyboardInteractivityNone
               : LayerShellQt::Window::KeyboardInteractivityOnDemand;
}

void markAsTransparentCanvas(QWidget* widget) {
    if(!widget) {
        return;
    }
    if(!widget->property(DesktopSurface::kTransparentCanvasProperty).toBool()) {
        // Detach any blur/animation helpers a QStyle (e.g. Darkly, Lightly, Kvantum) may have
        // already attached before this widget was tagged as a pass-through desktop canvas.
        if(QStyle* st = widget->style()) {
            st->unpolish(widget);
        }
        widget->setProperty(DesktopSurface::kTransparentCanvasProperty, true);
    }
}

void makePaletteTransparent(QWidget* widget) {
    if(!widget) {
        return;
    }
    QPalette pal = widget->palette();
    pal.setColor(QPalette::Window, Qt::transparent);
    pal.setColor(QPalette::Base, Qt::transparent);
    pal.setColor(QPalette::AlternateBase, Qt::transparent);
    widget->setPalette(pal);
}

void applyMutableLayerProperties(LayerShellQt::Window* layerWindow, const SurfaceConfig& config) {
    layerWindow->setLayer(toLayerShellLayer(config.layer));
    layerWindow->setKeyboardInteractivity(toKeyboardInteractivity(config.keyboardFocus));
    // exclusive_zone = 0 instructs the compositor to keep the surface inside usable space
    // without reserving space of its own, automatically honoring Noctalia bars and docks.
    // exclusive_zone = -1 stretches edge-to-edge across the entire physical output.
    layerWindow->setExclusiveZone(config.respectExclusiveZones ? 0 : -1);
    layerWindow->setMargins(config.margins);
}

} // namespace

bool DesktopSurface::isWaylandSession() {
    return QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
}

void DesktopSurface::prepareTransparentWidget(QWidget* root, QAbstractScrollArea* itemView) {
    if(root) {
        markAsTransparentCanvas(root);
        root->setAttribute(Qt::WA_TranslucentBackground, true);
        root->setAttribute(Qt::WA_NoSystemBackground, true);
        root->setAutoFillBackground(false);
        makePaletteTransparent(root);
    }

    if(itemView) {
        markAsTransparentCanvas(itemView);
        itemView->setAutoFillBackground(false);
        itemView->setAttribute(Qt::WA_NoSystemBackground, true);
        makePaletteTransparent(itemView);
        if(QWidget* vp = itemView->viewport()) {
            markAsTransparentCanvas(vp);
            vp->setAutoFillBackground(false);
            vp->setAttribute(Qt::WA_NoSystemBackground, true);
            makePaletteTransparent(vp);
        }
    }
}

void DesktopSurface::disableBlurBehind(QWidget* widget) {
#ifdef NOCTALIA_DESKTOP_HAS_KWINDOWSYSTEM
    if(!widget) {
        return;
    }
    if(QWindow* win = widget->windowHandle()) {
        KWindowEffects::enableBlurBehind(win, false);
        KWindowEffects::enableBackgroundContrast(win, false);
    }
#else
    Q_UNUSED(widget);
#endif
}

void DesktopSurface::configureWaylandLayer(QWidget* widget, const SurfaceConfig& config) {
    if(!widget || !isWaylandSession()) {
        return;
    }

    widget->winId();
    QWindow* win = widget->windowHandle();
    if(!win) {
        return;
    }

    LayerShellQt::Window* layerWindow = LayerShellQt::Window::get(win);
    if(!layerWindow) {
        return;
    }

    const LayerShellQt::Window::Anchors anchors =
        LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop)
        | LayerShellQt::Window::AnchorBottom
        | LayerShellQt::Window::AnchorLeft
        | LayerShellQt::Window::AnchorRight;
    layerWindow->setAnchors(anchors);
    layerWindow->setScope(config.scope.isEmpty() ? QStringLiteral("noctalia-desktop") : config.scope);
    applyMutableLayerProperties(layerWindow, config);

    if(config.targetScreen != nullptr) {
        win->setScreen(config.targetScreen);
        layerWindow->setWantsToBeOnActiveScreen(false);
        layerWindow->setScreen(nullptr);
    }
    else {
        layerWindow->setWantsToBeOnActiveScreen(true);
    }

    disableBlurBehind(widget);
}

void DesktopSurface::updateWaylandLayer(QWidget* widget, const SurfaceConfig& config) {
    if(!widget || !isWaylandSession()) {
        return;
    }

    QWindow* win = widget->windowHandle();
    if(!win) {
        return;
    }

    LayerShellQt::Window* layerWindow = LayerShellQt::Window::get(win);
    if(!layerWindow) {
        return;
    }

    applyMutableLayerProperties(layerWindow, config);
    disableBlurBehind(widget);
    if(win->isVisible()) {
        win->requestUpdate();
    }
}

} // namespace NoctaliaDesktop
