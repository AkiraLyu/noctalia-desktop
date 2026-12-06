/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef NOCTALIA_DESKTOP_WIDGETTRACKER_H
#define NOCTALIA_DESKTOP_WIDGETTRACKER_H

#include <QHash>
#include <QObject>
#include <QRect>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

class QFileSystemWatcher;
class QTimer;

namespace NoctaliaDesktop {

struct NoctaliaWidgetEntry {
    QString id;
    QString type;
    QString outputName;
    double cx = 0.0;
    double cy = 0.0;
    double boxWidth = 0.0;
    double boxHeight = 0.0;
    double placementWidth = 0.0;
    double placementHeight = 0.0;
    double rotationRad = 0.0;
    bool enabled = true;
};

struct NoctaliaWidgetsDocument {
    std::optional<bool> enabled;
    bool hasWidgetOrder = false;
    QStringList widgetOrder;
    QVector<NoctaliaWidgetEntry> widgets;
    std::optional<double> uiScale;
};

// Pure parser and geometry projection matching noctalia/src/config/config_service.cpp,
// desktop_widget_layout.h, and widget_transform.h.
class WidgetLayoutParser {
public:
    static NoctaliaWidgetsDocument parseToml(const QString& tomlContent);

    static NoctaliaWidgetsDocument mergeDocuments(
        const NoctaliaWidgetsDocument& baseConfig,
        const NoctaliaWidgetsDocument& stateOverrides);

    static QSizeF defaultBoxSizeForType(const QString& widgetType, double uiScale = 1.0);

    static QVector<QRect> computeOutputRects(
        const NoctaliaWidgetsDocument& doc,
        const QString& outputName,
        bool isPrimaryOutput,
        const QSize& outputLogicalSize,
        int paddingPx = 0);

    // Projects output-space rectangles (Noctalia desktop widgets use exclusive_zone = -1)
    // into a layer surface's local coordinates when bars/docks shrink the usable area.
    static QVector<QRect> mapOutputRectsToSurface(
        const QVector<QRect>& outputRects,
        const QPoint& surfaceOriginInOutput,
        const QSize& surfaceSize);

    // Parses DBus runtime exclusion spec: "x,y,w,h;x2,y2,w2,h2".
    static QVector<QRect> parseExclusionRectsSpec(const QString& spec);
};

class WidgetTracker : public QObject {
    Q_OBJECT
public:
    explicit WidgetTracker(QObject* parent = nullptr);
    ~WidgetTracker() override;

    void setEnabled(bool enabled);
    bool isEnabled() const { return enabled_; }

    void refresh();

    // Runtime overrides pushed over org.noctalia.Desktop.setExclusionRects().
    void setManualExclusionRects(const QString& screenName, const QVector<QRect>& rects);
    QVector<QRect> manualExclusionRects(const QString& screenName) const;

    // Exact widget regions (surface-local) for Wayland wl_surface::set_input_region subtraction.
    QVector<QRect> inputHoleRects(
        const QString& outputName,
        bool isPrimaryOutput,
        const QSize& outputLogicalSize,
        const QPoint& surfaceOriginInOutput = QPoint(),
        const QSize& surfaceLogicalSize = QSize()) const;

    // Padded regions (surface-local) for IconLayoutEngine placement avoidance.
    QVector<QRect> layoutExclusionRects(
        const QString& outputName,
        bool isPrimaryOutput,
        const QSize& outputLogicalSize,
        int paddingPx,
        const QPoint& surfaceOriginInOutput = QPoint(),
        const QSize& surfaceLogicalSize = QSize()) const;

    static QString noctaliaUserConfigPath();
    static QString noctaliaStateSettingsPath();

Q_SIGNALS:
    void widgetsChanged();

private:
    void rebuildWatches();

    bool enabled_;
    NoctaliaWidgetsDocument mergedDoc_;
    QHash<QString, QVector<QRect>> manualRects_;
    QFileSystemWatcher* watcher_;
    QTimer* debounceTimer_;
};

} // namespace NoctaliaDesktop

#endif // NOCTALIA_DESKTOP_WIDGETTRACKER_H
