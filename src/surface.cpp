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
#include <QCoreApplication>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QPalette>
#include <QScreen>
#include <QStyle>
#include <QTimer>
#include <QVariant>
#include <QWidget>
#include <QWindow>

#include <algorithm>
#include <memory>
#include <utility>

#include <LayerShellQt/window.h>

#ifdef NOCTALIA_DESKTOP_HAS_KWINDOWSYSTEM
#include <KWaylandExtras>
#include <KWindowEffects>
#include <kwindowsystem_version.h>
#endif

#ifdef NOCTALIA_DESKTOP_HAS_WAYLAND_INPUT_REGION
#include <QtGui/qguiapplication_platform.h>
#include <QtGui/qpa/qplatformwindow_p.h>
#include <wayland-client.h>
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

void unpolishIfUntagged(QWidget* widget) {
    if(!widget || widget->property(DesktopSurface::kTransparentCanvasProperty).toBool()) {
        return;
    }
    if(QStyle* st = widget->style()) {
        st->unpolish(widget);
    }
}

void markAsTransparentCanvas(QWidget* widget) {
    if(!widget) {
        return;
    }
    if(!widget->property(DesktopSurface::kTransparentCanvasProperty).toBool()) {
        // Detach any blur/animation helpers a QStyle (e.g. Darkly, Lightly, Kvantum) may have
        // already attached before this widget was tagged as a pass-through desktop canvas.
        unpolishIfUntagged(widget);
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
        if(!root->property(DesktopSurface::kTransparentCanvasProperty).toBool()) {
            // Unpolish any already-created non-window descendants (e.g. qt_scrollarea_hcontainer,
            // vcontainer, QScrollBar) BEFORE tagging root so ProxyStyle::unpolish forwards to the
            // base QStyle and detaches any helper already registered on root.
            const auto children = root->findChildren<QWidget*>();
            for(QWidget* child : children) {
                if(child && !child->isWindow()) {
                    unpolishIfUntagged(child);
                }
            }
        }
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

bool DesktopSurface::supportsInputRegionPassthrough() {
#ifdef NOCTALIA_DESKTOP_HAS_WAYLAND_INPUT_REGION
    return true;
#else
    return false;
#endif
}

bool DesktopSurface::setInputHoleRects(
    QWidget* widget,
    const QVector<QRect>& holeRects,
    bool commitSurface) {
#ifdef NOCTALIA_DESKTOP_HAS_WAYLAND_INPUT_REGION
    if(!widget || !isWaylandSession()) {
        return false;
    }
    QWindow* win = widget->windowHandle();
    if(!win) {
        return false;
    }
    auto* wlApp = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>() : nullptr;
    auto* wlWin = win->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if(!wlApp || !wlWin) {
        return false;
    }
    wl_compositor* compositor = wlApp->compositor();
    wl_surface* surface = wlWin->surface();
    if(!compositor || !surface) {
        return false;
    }

    const QRect surfaceRect(QPoint(0, 0), widget->size());
    QVector<QRect> clippedHoles;
    if(!surfaceRect.isEmpty()) {
        clippedHoles.reserve(holeRects.size());
        for(const QRect& hole : holeRects) {
            const QRect clipped = hole.intersected(surfaceRect);
            if(!clipped.isEmpty()) {
                clippedHoles.push_back(clipped);
            }
        }
    }

    if(clippedHoles.isEmpty()) {
        // nullptr restores the default full-surface input region per Wayland core spec.
        wl_surface_set_input_region(surface, nullptr);
        if(commitSurface) {
            wl_surface_commit(surface);
        }
        return true;
    }

    wl_region* region = wl_compositor_create_region(compositor);
    if(!region) {
        return false;
    }
    wl_region_add(region, 0, 0, surfaceRect.width(), surfaceRect.height());
    for(const QRect& hole : clippedHoles) {
        wl_region_subtract(region, hole.x(), hole.y(), hole.width(), hole.height());
    }
    wl_surface_set_input_region(surface, region);
    wl_region_destroy(region);
    if(commitSurface) {
        wl_surface_commit(surface);
    }
    return true;
#else
    Q_UNUSED(widget);
    Q_UNUSED(holeRects);
    Q_UNUSED(commitSurface);
    return false;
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

std::uint32_t DesktopSurface::lastInputSerial(QWindow* window) {
#ifdef NOCTALIA_DESKTOP_HAS_KWINDOWSYSTEM
    if(window && isWaylandSession()) {
        return KWaylandExtras::lastInputSerial(window);
    }
#else
    Q_UNUSED(window);
#endif
    return 0;
}

void DesktopSurface::requestActivationToken(
    QWindow* window,
    const QString& appId,
    std::function<void(const QString& token)> callback,
    std::uint32_t explicitSerial,
    int timeoutMs) {
    if(!callback) {
        return;
    }
#ifdef NOCTALIA_DESKTOP_HAS_KWINDOWSYSTEM
    if(!window || !isWaylandSession() || !qApp) {
        callback(QString());
        return;
    }

    struct TokenRequestState {
        bool completed = false;
        std::function<void(const QString&)> cb;
    };
    auto state = std::make_shared<TokenRequestState>();
    state->cb = std::move(callback);

    auto finish = [state](const QString& token) {
        if(state->completed) {
            return;
        }
        state->completed = true;
        auto cb = std::move(state->cb);
        if(cb) {
            cb(token);
        }
    };

    const std::uint32_t serial = (explicitSerial != 0)
                                     ? explicitSerial
                                     : KWaylandExtras::lastInputSerial(window);
    const int clampedTimeoutMs = std::clamp(timeoutMs, 10, 2000);

#if KWINDOWSYSTEM_VERSION >= QT_VERSION_CHECK(6, 19, 0)
    const QFuture<QString> future = (serial != 0)
                                        ? KWaylandExtras::xdgActivationToken(window, serial, appId)
                                        : KWaylandExtras::xdgActivationToken(window, appId);
    if(future.isFinished()) {
        const QString token = (future.isValid() && future.resultCount() > 0)
                                  ? future.result()
                                  : QString();
        finish(token);
        return;
    }

    auto* watcher = new QFutureWatcher<QString>(qApp);
    QObject::connect(watcher, &QFutureWatcher<QString>::finished, qApp, [watcher, finish] {
        const QFuture<QString> f = watcher->future();
        const QString token = (f.isValid() && f.resultCount() > 0) ? f.result() : QString();
        watcher->deleteLater();
        finish(token);
    });
    watcher->setFuture(future);
    QTimer::singleShot(clampedTimeoutMs, qApp, [finish] {
        finish(QString());
    });
#else
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = QObject::connect(
        KWaylandExtras::self(),
        &KWaylandExtras::xdgActivationTokenArrived,
        qApp,
        [serial, conn, finish](int arrivedSerial, const QString& token) {
            if(static_cast<std::uint32_t>(arrivedSerial) != serial) {
                return;
            }
            QObject::disconnect(*conn);
            finish(token);
        });
    KWaylandExtras::requestXdgActivationToken(window, serial, appId);
    QTimer::singleShot(clampedTimeoutMs, qApp, [conn, finish] {
        QObject::disconnect(*conn);
        finish(QString());
    });
#endif
#else
    Q_UNUSED(window);
    Q_UNUSED(appId);
    Q_UNUSED(explicitSerial);
    Q_UNUSED(timeoutMs);
    callback(QString());
#endif
}

} // namespace NoctaliaDesktop
