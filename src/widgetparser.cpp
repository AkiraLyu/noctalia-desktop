/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "widgettracker.h"

#include <QHash>

#include <algorithm>
#include <cmath>

namespace NoctaliaDesktop {

namespace {

constexpr double kMinVisibleFraction = 0.5;

QString stripTomlComment(const QString& line) {
    bool inDouble = false;
    bool inSingle = false;
    bool escaped = false;
    for(qsizetype i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        if(escaped) {
            escaped = false;
            continue;
        }
        if(inDouble && ch == QLatin1Char('\\')) {
            escaped = true;
            continue;
        }
        if(!inSingle && ch == QLatin1Char('"')) {
            inDouble = !inDouble;
            continue;
        }
        if(!inDouble && ch == QLatin1Char('\'')) {
            inSingle = !inSingle;
            continue;
        }
        if(!inDouble && !inSingle && ch == QLatin1Char('#')) {
            return line.left(i);
        }
    }
    return line;
}

QString unquoteTomlString(QString raw) {
    raw = raw.trimmed();
    if(raw.size() >= 2 && raw.startsWith(QLatin1Char('"')) && raw.endsWith(QLatin1Char('"'))) {
        QString inner = raw.mid(1, raw.size() - 2);
        QString result;
        result.reserve(inner.size());
        for(qsizetype i = 0; i < inner.size(); ++i) {
            if(inner.at(i) == QLatin1Char('\\') && i + 1 < inner.size()) {
                const QChar next = inner.at(++i);
                if(next == QLatin1Char('"') || next == QLatin1Char('\\')) {
                    result.append(next);
                }
                else if(next == QLatin1Char('n')) {
                    result.append(QLatin1Char('\n'));
                }
                else if(next == QLatin1Char('t')) {
                    result.append(QLatin1Char('\t'));
                }
                else {
                    result.append(next);
                }
            }
            else {
                result.append(inner.at(i));
            }
        }
        return result;
    }
    if(raw.size() >= 2 && raw.startsWith(QLatin1Char('\'')) && raw.endsWith(QLatin1Char('\''))) {
        return raw.mid(1, raw.size() - 2);
    }
    return raw;
}

QStringList splitTomlSectionPath(const QString& header) {
    QStringList parts;
    QString current;
    bool inDouble = false;
    bool inSingle = false;
    bool escaped = false;

    for(qsizetype i = 0; i < header.size(); ++i) {
        const QChar ch = header.at(i);
        if(escaped) {
            current.append(ch);
            escaped = false;
            continue;
        }
        if(inDouble && ch == QLatin1Char('\\')) {
            current.append(ch);
            escaped = true;
            continue;
        }
        if(!inSingle && ch == QLatin1Char('"')) {
            inDouble = !inDouble;
            current.append(ch);
            continue;
        }
        if(!inDouble && ch == QLatin1Char('\'')) {
            inSingle = !inSingle;
            current.append(ch);
            continue;
        }
        if(!inDouble && !inSingle && ch == QLatin1Char('.')) {
            parts.append(unquoteTomlString(current));
            current.clear();
            continue;
        }
        current.append(ch);
    }
    if(!current.trimmed().isEmpty()) {
        parts.append(unquoteTomlString(current));
    }
    return parts;
}

bool parseBoolValue(const QString& raw, bool& out) {
    const QString v = raw.trimmed();
    if(v == QLatin1String("true")) {
        out = true;
        return true;
    }
    if(v == QLatin1String("false")) {
        out = false;
        return true;
    }
    return false;
}

bool parseFiniteDouble(const QString& raw, double& out) {
    QString cleaned = raw.trimmed();
    cleaned.remove(QLatin1Char('_')); // TOML numeric separators
    bool ok = false;
    const double val = cleaned.toDouble(&ok);
    if(ok && std::isfinite(val)) {
        out = val;
        return true;
    }
    return false;
}

QStringList parseStringArray(const QString& arrayText) {
    QStringList items;
    const qsizetype open = arrayText.indexOf(QLatin1Char('['));
    const qsizetype close = arrayText.lastIndexOf(QLatin1Char(']'));
    if(open < 0 || close <= open) {
        return items;
    }
    const QString body = arrayText.mid(open + 1, close - open - 1);
    QString token;
    bool inDouble = false;
    bool inSingle = false;
    bool escaped = false;
    for(qsizetype i = 0; i < body.size(); ++i) {
        const QChar ch = body.at(i);
        if(escaped) {
            token.append(ch);
            escaped = false;
            continue;
        }
        if(inDouble && ch == QLatin1Char('\\')) {
            token.append(ch);
            escaped = true;
            continue;
        }
        if(!inSingle && ch == QLatin1Char('"')) {
            inDouble = !inDouble;
            token.append(ch);
            continue;
        }
        if(!inDouble && ch == QLatin1Char('\'')) {
            inSingle = !inSingle;
            token.append(ch);
            continue;
        }
        if(!inDouble && !inSingle && ch == QLatin1Char(',')) {
            const QString s = unquoteTomlString(token);
            if(!s.isEmpty()) {
                items.append(s);
            }
            token.clear();
            continue;
        }
        token.append(ch);
    }
    const QString tail = unquoteTomlString(token);
    if(!tail.isEmpty()) {
        items.append(tail);
    }
    return items;
}

bool hasBalancedBrackets(const QString& value) {
    bool inDouble = false;
    bool inSingle = false;
    bool escaped = false;
    int depth = 0;
    for(qsizetype i = 0; i < value.size(); ++i) {
        const QChar ch = value.at(i);
        if(escaped) {
            escaped = false;
            continue;
        }
        if(inDouble && ch == QLatin1Char('\\')) {
            escaped = true;
            continue;
        }
        if(!inSingle && ch == QLatin1Char('"')) {
            inDouble = !inDouble;
            continue;
        }
        if(!inDouble && ch == QLatin1Char('\'')) {
            inSingle = !inSingle;
            continue;
        }
        if(!inDouble && !inSingle) {
            if(ch == QLatin1Char('[')) {
                ++depth;
            }
            else if(ch == QLatin1Char(']')) {
                --depth;
            }
        }
    }
    return depth <= 0;
}

} // namespace

NoctaliaWidgetsDocument WidgetLayoutParser::parseToml(const QString& tomlContent) {
    NoctaliaWidgetsDocument doc;
    enum class SectionKind {
        Other,
        Accessibility,
        DesktopWidgetsRoot,
        DesktopWidgetItem
    };

    SectionKind section = SectionKind::Other;
    int currentWidgetIdx = -1;
    QHash<QString, int> widgetIndexByKey;

    auto ensureWidget = [&](const QString& key) -> int {
        auto it = widgetIndexByKey.constFind(key);
        if(it != widgetIndexByKey.cend()) {
            return it.value();
        }
        NoctaliaWidgetEntry entry;
        entry.id = key;
        const int idx = static_cast<int>(doc.widgets.size());
        doc.widgets.push_back(std::move(entry));
        widgetIndexByKey.insert(key, idx);
        return idx;
    };

    const QStringList lines = tomlContent.split(QLatin1Char('\n'));
    bool collectingWidgetOrder = false;
    QString widgetOrderBuffer;

    for(const QString& rawLine : lines) {
        const QString line = stripTomlComment(rawLine).trimmed();
        if(line.isEmpty()) {
            continue;
        }

        if(collectingWidgetOrder) {
            widgetOrderBuffer.append(QLatin1Char(' '));
            widgetOrderBuffer.append(line);
            if(hasBalancedBrackets(widgetOrderBuffer)) {
                doc.hasWidgetOrder = true;
                doc.widgetOrder = parseStringArray(widgetOrderBuffer);
                widgetOrderBuffer.clear();
                collectingWidgetOrder = false;
            }
            continue;
        }

        if(line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))
           && !line.startsWith(QLatin1String("[["))) {
            const QString header = line.mid(1, line.size() - 2).trimmed();
            const QStringList parts = splitTomlSectionPath(header);
            currentWidgetIdx = -1;

            if(parts.size() == 1 && parts[0] == QLatin1String("accessibility")) {
                section = SectionKind::Accessibility;
            }
            else if(parts.size() == 1 && parts[0] == QLatin1String("desktop_widgets")) {
                section = SectionKind::DesktopWidgetsRoot;
            }
            else if(parts.size() == 3
                    && parts[0] == QLatin1String("desktop_widgets")
                    && parts[1] == QLatin1String("widget")
                    && !parts[2].isEmpty()) {
                section = SectionKind::DesktopWidgetItem;
                currentWidgetIdx = ensureWidget(parts[2]);
            }
            else {
                // Deliberately ignore [desktop_widgets.widget.<id>.settings] and other sections
                // so nested keys like `enabled` cannot overwrite the widget's top-level state.
                section = SectionKind::Other;
            }
            continue;
        }

        if(section == SectionKind::Other) {
            continue;
        }

        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if(eq <= 0) {
            continue;
        }
        const QString key = unquoteTomlString(line.left(eq));
        const QString val = line.mid(eq + 1).trimmed();

        if(section == SectionKind::Accessibility) {
            double scale = 1.0;
            if(key == QLatin1String("ui_scale") && parseFiniteDouble(val, scale) && scale > 0.1) {
                doc.uiScale = std::clamp(scale, 0.5, 3.0);
            }
        }
        else if(section == SectionKind::DesktopWidgetsRoot) {
            if(key == QLatin1String("enabled")) {
                bool b = true;
                if(parseBoolValue(val, b)) {
                    doc.enabled = b;
                }
            }
            else if(key == QLatin1String("widget_order") && val.startsWith(QLatin1Char('['))) {
                if(hasBalancedBrackets(val)) {
                    doc.hasWidgetOrder = true;
                    doc.widgetOrder = parseStringArray(val);
                }
                else {
                    collectingWidgetOrder = true;
                    widgetOrderBuffer = val;
                }
            }
        }
        else if(section == SectionKind::DesktopWidgetItem && currentWidgetIdx >= 0) {
            NoctaliaWidgetEntry& w = doc.widgets[currentWidgetIdx];
            double num = 0.0;
            bool b = false;
            if(key == QLatin1String("id")) {
                const QString s = unquoteTomlString(val);
                if(!s.isEmpty()) {
                    w.id = s;
                }
            }
            else if(key == QLatin1String("type")) {
                w.type = unquoteTomlString(val);
            }
            else if(key == QLatin1String("output")) {
                w.outputName = unquoteTomlString(val);
            }
            else if(key == QLatin1String("cx") && parseFiniteDouble(val, num)) {
                w.cx = num;
            }
            else if(key == QLatin1String("cy") && parseFiniteDouble(val, num)) {
                w.cy = num;
            }
            else if(key == QLatin1String("box_width") && parseFiniteDouble(val, num)) {
                w.boxWidth = std::max(0.0, num);
            }
            else if(key == QLatin1String("box_height") && parseFiniteDouble(val, num)) {
                w.boxHeight = std::max(0.0, num);
            }
            else if(key == QLatin1String("placement_width") && parseFiniteDouble(val, num)) {
                w.placementWidth = std::max(0.0, num);
            }
            else if(key == QLatin1String("placement_height") && parseFiniteDouble(val, num)) {
                w.placementHeight = std::max(0.0, num);
            }
            else if(key == QLatin1String("rotation") && parseFiniteDouble(val, num)) {
                w.rotationRad = num;
            }
            else if(key == QLatin1String("enabled") && parseBoolValue(val, b)) {
                w.enabled = b;
            }
        }
    }

    return doc;
}

NoctaliaWidgetsDocument WidgetLayoutParser::mergeDocuments(
    const NoctaliaWidgetsDocument& baseConfig,
    const NoctaliaWidgetsDocument& stateOverrides) {

    NoctaliaWidgetsDocument merged = baseConfig;
    if(stateOverrides.enabled.has_value()) {
        merged.enabled = stateOverrides.enabled;
    }
    if(stateOverrides.uiScale.has_value()) {
        merged.uiScale = stateOverrides.uiScale;
    }
    if(stateOverrides.hasWidgetOrder) {
        merged.hasWidgetOrder = true;
        merged.widgetOrder = stateOverrides.widgetOrder;
    }

    QHash<QString, int> idxById;
    for(int i = 0; i < merged.widgets.size(); ++i) {
        idxById.insert(merged.widgets[i].id, i);
    }
    for(const NoctaliaWidgetEntry& ovr : stateOverrides.widgets) {
        auto it = idxById.constFind(ovr.id);
        if(it != idxById.cend()) {
            merged.widgets[it.value()] = ovr;
        }
        else {
            idxById.insert(ovr.id, static_cast<int>(merged.widgets.size()));
            merged.widgets.push_back(ovr);
        }
    }

    return merged;
}

QSizeF WidgetLayoutParser::defaultBoxSizeForType(const QString& widgetType, double uiScale) {
    const double scale = std::clamp(uiScale, 0.5, 3.0);
    const QString t = widgetType.trimmed().toLower();
    if(t == QLatin1String("clock")) {
        return QSizeF(220.0 * scale, 110.0 * scale);
    }
    if(t == QLatin1String("weather")) {
        return QSizeF(240.0 * scale, 120.0 * scale);
    }
    if(t == QLatin1String("media") || t == QLatin1String("media_player")) {
        return QSizeF(280.0 * scale, 120.0 * scale);
    }
    if(t == QLatin1String("system_monitor") || t == QLatin1String("sysmon")) {
        return QSizeF(260.0 * scale, 150.0 * scale);
    }
    if(t == QLatin1String("audio_visualizer")) {
        return QSizeF(320.0 * scale, 96.0 * scale);
    }
    if(t == QLatin1String("label")) {
        return QSizeF(180.0 * scale, 56.0 * scale);
    }
    if(t == QLatin1String("sticker")) {
        return QSizeF(160.0 * scale, 160.0 * scale);
    }
    return QSizeF(220.0 * scale, 140.0 * scale);
}

QVector<QRect> WidgetLayoutParser::computeOutputRects(
    const NoctaliaWidgetsDocument& doc,
    const QString& outputName,
    bool isPrimaryOutput,
    const QSize& outputLogicalSize,
    int paddingPx) {

    QVector<QRect> rects;
    if(doc.enabled.has_value() && !*doc.enabled) {
        return rects;
    }
    if(outputLogicalSize.width() <= 0 || outputLogicalSize.height() <= 0) {
        return rects;
    }

    // Match Noctalia's parseWidgetsPlacementSection: when widget_order is specified,
    // only ids listed in widget_order are active.
    QVector<NoctaliaWidgetEntry> active;
    if(doc.hasWidgetOrder) {
        for(const QString& id : doc.widgetOrder) {
            for(const NoctaliaWidgetEntry& w : doc.widgets) {
                if(w.id == id) {
                    active.push_back(w);
                    break;
                }
            }
        }
    }
    else {
        active = doc.widgets;
    }

    const double outW = static_cast<double>(outputLogicalSize.width());
    const double outH = static_cast<double>(outputLogicalSize.height());
    const double uiScale = doc.uiScale.value_or(1.0);
    const int pad = std::max(0, paddingPx);
    const QRect outputBounds(0, 0, outputLogicalSize.width(), outputLogicalSize.height());

    for(const NoctaliaWidgetEntry& w : active) {
        if(!w.enabled || w.id.isEmpty() || w.type.isEmpty()) {
            continue;
        }
        const bool outputMatches = w.outputName.isEmpty()
                                       ? isPrimaryOutput
                                       : (w.outputName == outputName);
        if(!outputMatches) {
            continue;
        }

        double cx = w.cx;
        double cy = w.cy;
        if(w.placementWidth > 0.0 && w.placementHeight > 0.0
           && (w.placementWidth != outW || w.placementHeight != outH)) {
            cx *= outW / w.placementWidth;
            cy *= outH / w.placementHeight;
        }

        const QSizeF fallback = defaultBoxSizeForType(w.type, uiScale);
        const double width = std::max(1.0, w.boxWidth > 0.0 ? w.boxWidth : fallback.width());
        const double height = std::max(1.0, w.boxHeight > 0.0 ? w.boxHeight : fallback.height());

        const double cosTheta = std::cos(w.rotationRad);
        const double sinTheta = std::sin(w.rotationRad);
        const double aabbW = std::abs(width * cosTheta) + std::abs(height * sinTheta);
        const double aabbH = std::abs(width * sinTheta) + std::abs(height * cosTheta);
        const double halfW = aabbW * 0.5;
        const double halfH = aabbH * 0.5;

        // Match clampWidgetCenterToOutput(..., kDesktopWidgetMinVisibleFraction = 0.5).
        const double minVisW = std::min(outW, aabbW * kMinVisibleFraction);
        const double minVisH = std::min(outH, aabbH * kMinVisibleFraction);
        cx = std::clamp(cx, minVisW - halfW, outW - minVisW + halfW);
        cy = std::clamp(cy, minVisH - halfH, outH - minVisH + halfH);

        const int left = static_cast<int>(std::floor(cx - halfW)) - pad;
        const int top = static_cast<int>(std::floor(cy - halfH)) - pad;
        const int right = static_cast<int>(std::ceil(cx + halfW)) + pad;
        const int bottom = static_cast<int>(std::ceil(cy + halfH)) + pad;

        const QRect clipped = QRect(QPoint(left, top), QPoint(right - 1, bottom - 1)).intersected(outputBounds);
        if(!clipped.isEmpty()) {
            rects.push_back(clipped);
        }
    }

    return rects;
}

QVector<QRect> WidgetLayoutParser::mapOutputRectsToSurface(
    const QVector<QRect>& outputRects,
    const QPoint& surfaceOriginInOutput,
    const QSize& surfaceSize) {
    QVector<QRect> mapped;
    mapped.reserve(outputRects.size());
    const bool hasBounds = surfaceSize.width() > 0 && surfaceSize.height() > 0;
    const QRect surfaceBounds(0, 0, surfaceSize.width(), surfaceSize.height());
    for(const QRect& r : outputRects) {
        if(r.isEmpty()) {
            continue;
        }
        const QRect shifted = r.translated(-surfaceOriginInOutput);
        const QRect clipped = hasBounds ? shifted.intersected(surfaceBounds) : shifted;
        if(!clipped.isEmpty()) {
            mapped.push_back(clipped);
        }
    }
    return mapped;
}

QVector<QRect> WidgetLayoutParser::parseExclusionRectsSpec(const QString& spec) {
    QVector<QRect> rects;
    const QString trimmed = spec.trimmed();
    if(trimmed.isEmpty()) {
        return rects;
    }
    const QStringList entries = trimmed.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for(const QString& entry : entries) {
        const QStringList nums = entry.trimmed().split(QLatin1Char(','), Qt::SkipEmptyParts);
        if(nums.size() != 4) {
            continue;
        }
        bool okX = false, okY = false, okW = false, okH = false;
        const int x = nums[0].trimmed().toInt(&okX);
        const int y = nums[1].trimmed().toInt(&okY);
        const int w = nums[2].trimmed().toInt(&okW);
        const int h = nums[3].trimmed().toInt(&okH);
        if(okX && okY && okW && okH && w > 0 && h > 0) {
            rects.push_back(QRect(x, y, w, h));
        }
    }
    return rects;
}

} // namespace NoctaliaDesktop
