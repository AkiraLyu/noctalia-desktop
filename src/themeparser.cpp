/*
 * Copyright (C) 2026  Noctalia Desktop contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "thememanager.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace NoctaliaDesktop {

namespace {

QColor blendColors(const QColor& a, const QColor& b, qreal t) {
    t = std::clamp(t, 0.0, 1.0);
    return QColor::fromRgbF(
        static_cast<float>(a.redF() * (1.0 - t) + b.redF() * t),
        static_cast<float>(a.greenF() * (1.0 - t) + b.greenF() * t),
        static_cast<float>(a.blueF() * (1.0 - t) + b.blueF() * t),
        static_cast<float>(a.alphaF() * (1.0 - t) + b.alphaF() * t));
}

QColor readColorKey(const QJsonObject& obj, std::initializer_list<const char*> keys) {
    for(const char* key : keys) {
        const QJsonValue val = obj.value(QLatin1String(key));
        if(val.isString()) {
            const QColor c = QColor::fromString(val.toString().trimmed());
            if(c.isValid()) {
                return c;
            }
        }
    }
    return QColor();
}

double linearizeChannel(double c) {
    return (c <= 0.03928) ? (c / 12.92) : std::pow((c + 0.055) / 1.055, 2.4);
}

} // namespace

double ThemePaletteParser::relativeLuminance(const QColor& color) {
    if(!color.isValid()) {
        return 0.0;
    }
    const double r = linearizeChannel(color.redF());
    const double g = linearizeChannel(color.greenF());
    const double b = linearizeChannel(color.blueF());
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

QColor ThemePaletteParser::contrastTextColor(const QColor& background) {
    return (relativeLuminance(background) > 0.36) ? QColor(0x14, 0x15, 0x1a) : QColor(Qt::white);
}

ParsedPaletteTokens ThemePaletteParser::parseJson(const QByteArray& jsonBytes, bool preferDark) {
    ParsedPaletteTokens out;
    QJsonParseError parseErr{};
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &parseErr);
    if(parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        return out;
    }

    const QJsonObject root = doc.object();

    // 1. Noctalia --both nested format: { "dark": { ... }, "light": { ... } }
    QJsonObject tokenObj = root;
    const QString primaryVariant = preferDark ? QStringLiteral("dark") : QStringLiteral("light");
    const QString fallbackVariant = preferDark ? QStringLiteral("light") : QStringLiteral("dark");
    if(root.value(primaryVariant).isObject()) {
        tokenObj = root.value(primaryVariant).toObject();
        out.format = QStringLiteral("noctalia-json-") + primaryVariant;
    }
    else if(root.value(fallbackVariant).isObject()) {
        tokenObj = root.value(fallbackVariant).toObject();
        out.format = QStringLiteral("noctalia-json-") + fallbackVariant;
    }
    else if(root.value(QStringLiteral("colors")).isObject() && !root.contains(QStringLiteral("primary"))) {
        // 2. Pywal compatibility format: { "special": {...}, "colors": { "color4": ... } }
        const QJsonObject colors = root.value(QStringLiteral("colors")).toObject();
        const QJsonObject special = root.value(QStringLiteral("special")).toObject();
        out.primary = readColorKey(colors, {"primary", "color4", "color12", "color6"});
        out.onPrimary = readColorKey(colors, {"on_primary"});
        out.surface = readColorKey(special, {"background"});
        out.onSurface = readColorKey(special, {"foreground"});
        out.outline = readColorKey(colors, {"color8", "color7"});
        out.valid = out.primary.isValid();
        if(out.valid) {
            out.format = QStringLiteral("pywal-json");
        }
        return out;
    }
    else {
        out.format = QStringLiteral("noctalia-json");
    }

    out.primary = readColorKey(tokenObj, {"primary", "mPrimary", "source_color", "accent"});
    out.onPrimary = readColorKey(tokenObj, {"on_primary", "mOnPrimary"});
    out.surface = readColorKey(tokenObj, {"surface_container_high", "surface_container", "surface", "mSurface", "background"});
    out.onSurface = readColorKey(tokenObj, {"on_surface", "mOnSurface", "on_background"});
    out.outline = readColorKey(tokenObj, {"outline_variant", "outline", "mOutline"});
    out.shadow = readColorKey(tokenObj, {"shadow", "mShadow"});
    out.valid = out.primary.isValid();
    return out;
}

QString ThemePaletteParser::parseNoctaliaThemeModeToml(const QString& tomlContent) {
    static const QRegularExpression sectionRe(QStringLiteral("^\\s*\\[([^\\]]+)\\]\\s*$"));
    static const QRegularExpression modeRe(QStringLiteral("^\\s*mode\\s*=\\s*\"(dark|light)\""));

    bool inThemeSection = false;
    const QStringList lines = tomlContent.split(QLatin1Char('\n'));
    for(const QString& rawLine : lines) {
        const QString line = rawLine.trimmed();
        if(line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        const QRegularExpressionMatch secMatch = sectionRe.match(line);
        if(secMatch.hasMatch()) {
            inThemeSection = (secMatch.captured(1).trimmed() == QLatin1String("theme"));
            continue;
        }
        if(inThemeSection) {
            const QRegularExpressionMatch modeMatch = modeRe.match(line);
            if(modeMatch.hasMatch()) {
                return modeMatch.captured(1).toLower();
            }
        }
    }
    return QString();
}

DesktopTheme ThemePaletteParser::buildTheme(
    bool isDark,
    const QColor& baseLabelColor,
    const QColor& baseShadowColor,
    const QColor& accent,
    const QColor& onAccent,
    const QColor& surface,
    const QColor& onSurface,
    const QColor& outline,
    const QString& source) {

    DesktopTheme t;
    t.isDark = isDark;
    t.labelColor = baseLabelColor.isValid() ? baseLabelColor : QColor(Qt::white);
    t.labelShadowColor = baseShadowColor.isValid() ? baseShadowColor : QColor(0, 0, 0, 195);

    QColor resolvedAccent = accent.isValid() ? accent : QColor(0x50, 0x58, 0xb1);
    resolvedAccent.setAlpha(242);
    t.accentColor = resolvedAccent;
    t.onAccentColor = onAccent.isValid() ? onAccent : contrastTextColor(resolvedAccent);

    // Unfocused desktop selection pill: softly muted neutral tinted with accent.
    const QColor neutralBase = isDark ? QColor(0x3c, 0x3f, 0x4a) : QColor(0x56, 0x5b, 0x68);
    QColor muted = blendColors(neutralBase, resolvedAccent, 0.25);
    muted.setAlpha(212);
    t.inactivePillColor = muted;
    t.onInactivePillColor = contrastTextColor(muted);

    // macOS-style translucent rounded icon backing plate & subtle hairline border.
    if(isDark) {
        t.iconSelectFill = QColor(255, 255, 255, 42);
        t.iconSelectBorder = QColor(255, 255, 255, 118);
        t.iconHoverFill = QColor(255, 255, 255, 24);
    }
    else {
        t.iconSelectFill = QColor(0, 0, 0, 52);
        t.iconSelectBorder = QColor(0, 0, 0, 76);
        t.iconHoverFill = QColor(0, 0, 0, 30);
    }

    QColor rbFill = resolvedAccent;
    rbFill.setAlpha(56);
    QColor rbBorder = resolvedAccent;
    rbBorder.setAlpha(220);
    t.rubberBandFill = rbFill;
    t.rubberBandBorder = rbBorder;

    if(surface.isValid()) {
        QColor s = surface;
        s.setAlpha(242);
        t.surfaceColor = s;
    }
    else {
        t.surfaceColor = isDark ? QColor(0x1e, 0x1f, 0x2b, 242) : QColor(0xf6, 0xf6, 0xfa, 244);
    }

    t.onSurfaceColor = onSurface.isValid() ? onSurface : contrastTextColor(t.surfaceColor);

    if(outline.isValid()) {
        QColor o = outline;
        o.setAlpha(140);
        t.outlineColor = o;
    }
    else {
        t.outlineColor = isDark ? QColor(255, 255, 255, 58) : QColor(0, 0, 0, 48);
    }

    t.source = source.isEmpty() ? QStringLiteral("default") : source;
    return t;
}

QString ThemePaletteParser::labelBackdropToString(LabelBackdropStyle style) {
    switch(style) {
    case LabelBackdropStyle::ThemePill:
        return QStringLiteral("theme-pill");
    case LabelBackdropStyle::Halo:
        return QStringLiteral("halo");
    case LabelBackdropStyle::ScrimPill:
    default:
        return QStringLiteral("scrim");
    }
}

LabelBackdropStyle ThemePaletteParser::labelBackdropFromString(const QString& str) {
    const QString lowered = str.trimmed().toLower();
    if(lowered == QLatin1String("theme-pill") || lowered == QLatin1String("theme")
       || lowered == QLatin1String("glass")) {
        return LabelBackdropStyle::ThemePill;
    }
    if(lowered == QLatin1String("halo") || lowered == QLatin1String("shadow")
       || lowered == QLatin1String("none")) {
        return LabelBackdropStyle::Halo;
    }
    return LabelBackdropStyle::ScrimPill;
}

int ThemePaletteParser::renameSelectionLength(const QString& fileName, bool isDir) {
    if(fileName.isEmpty() || isDir) {
        return static_cast<int>(fileName.size());
    }
    const qsizetype dot = fileName.lastIndexOf(QLatin1Char('.'));
    if(dot <= 0 || dot == fileName.size() - 1) {
        return static_cast<int>(fileName.size());
    }
    return static_cast<int>(dot);
}

} // namespace NoctaliaDesktop
