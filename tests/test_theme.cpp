#include "thememanager.h"

#include <cstdlib>
#include <iostream>

using NoctaliaDesktop::DesktopTheme;
using NoctaliaDesktop::ParsedPaletteTokens;
using NoctaliaDesktop::ThemePaletteParser;

namespace {

int g_failures = 0;

void expect(bool cond, const char* expr, int line) {
    if(!cond) {
        std::cerr << "FAIL at line " << line << ": " << expr << '\n';
        ++g_failures;
    }
}

#define EXPECT(cond) expect((cond), #cond, __LINE__)

void testFlatNoctaliaJson() {
    const QByteArray payload = R"json({
        "source_color": "#5058b1",
        "primary": "#5058b1",
        "on_primary": "#ffffff",
        "surface_container_high": "#ececf4",
        "on_surface": "#1c1d26",
        "outline_variant": "#c6c7d6",
        "shadow": "#000000"
    })json";

    const ParsedPaletteTokens tok = ThemePaletteParser::parseJson(payload, false);
    EXPECT(tok.valid);
    EXPECT(tok.primary == QColor("#5058b1"));
    EXPECT(tok.onPrimary == QColor("#ffffff"));
    EXPECT(tok.surface == QColor("#ececf4"));
    EXPECT(tok.onSurface == QColor("#1c1d26"));
    EXPECT(tok.outline == QColor("#c6c7d6"));
    EXPECT(tok.shadow == QColor("#000000"));
    EXPECT(tok.format == QStringLiteral("noctalia-json"));
}

void testNestedBothVariantJson() {
    const QByteArray payload = R"json({
        "dark": {
            "primary": "#bfc2ff",
            "on_primary": "#1f2578",
            "surface": "#13131b"
        },
        "light": {
            "primary": "#5058b1",
            "on_primary": "#ffffff",
            "surface": "#fbf8ff"
        }
    })json";

    const ParsedPaletteTokens darkTok = ThemePaletteParser::parseJson(payload, true);
    EXPECT(darkTok.valid);
    EXPECT(darkTok.primary == QColor("#bfc2ff"));
    EXPECT(darkTok.onPrimary == QColor("#1f2578"));
    EXPECT(darkTok.format == QStringLiteral("noctalia-json-dark"));

    const ParsedPaletteTokens lightTok = ThemePaletteParser::parseJson(payload, false);
    EXPECT(lightTok.valid);
    EXPECT(lightTok.primary == QColor("#5058b1"));
    EXPECT(lightTok.onPrimary == QColor("#ffffff"));
    EXPECT(lightTok.format == QStringLiteral("noctalia-json-light"));
}

void testCamelCaseAndPywalFormats() {
    const QByteArray camel = R"json({ "mPrimary": "#3b82f6", "mSurface": "#101218" })json";
    const ParsedPaletteTokens cTok = ThemePaletteParser::parseJson(camel, true);
    EXPECT(cTok.valid);
    EXPECT(cTok.primary == QColor("#3b82f6"));
    EXPECT(cTok.surface == QColor("#101218"));

    const QByteArray pywal = R"json({
        "special": { "background": "#0b0d14", "foreground": "#e6e8f0" },
        "colors": { "color4": "#6c78d8", "color8": "#44485c" }
    })json";
    const ParsedPaletteTokens pTok = ThemePaletteParser::parseJson(pywal, true);
    EXPECT(pTok.valid);
    EXPECT(pTok.primary == QColor("#6c78d8"));
    EXPECT(pTok.surface == QColor("#0b0d14"));
    EXPECT(pTok.onSurface == QColor("#e6e8f0"));
    EXPECT(pTok.format == QStringLiteral("pywal-json"));
}

void testInvalidJsonRejected() {
    EXPECT(!ThemePaletteParser::parseJson("{bad json", true).valid);
    EXPECT(!ThemePaletteParser::parseJson("[]", true).valid);
    EXPECT(!ThemePaletteParser::parseJson(R"({"surface":"#000000"})", true).valid);
}

void testNoctaliaTomlModeParsing() {
    const QString toml = QStringLiteral(
        "[bar]\n"
        "mode = \"dark\"\n"
        "\n"
        "[theme]\n"
        "builtin = \"Noctalia\"\n"
        "mode = \"light\"\n"
        "\n"
        "[wallpaper]\n"
        "mode = \"dark\"\n");
    EXPECT(ThemePaletteParser::parseNoctaliaThemeModeToml(toml) == QStringLiteral("light"));

    const QString darkToml = QStringLiteral("[theme]\nmode = \"dark\"\n");
    EXPECT(ThemePaletteParser::parseNoctaliaThemeModeToml(darkToml) == QStringLiteral("dark"));
    EXPECT(ThemePaletteParser::parseNoctaliaThemeModeToml(QStringLiteral("[other]\nmode = \"dark\"\n")).isEmpty());
}

void testContrastAndBuildTheme() {
    EXPECT(ThemePaletteParser::contrastTextColor(QColor("#5058b1")) == QColor(Qt::white));
    EXPECT(ThemePaletteParser::contrastTextColor(QColor("#fff59b")) == QColor(0x14, 0x15, 0x1a));

    const DesktopTheme lightTheme = ThemePaletteParser::buildTheme(
        false, Qt::white, QColor(0, 0, 0, 195), QColor("#5058b1"), QColor(), QColor(), QColor(), QColor(), QStringLiteral("test"));
    EXPECT(!lightTheme.isDark);
    EXPECT(lightTheme.onAccentColor == QColor(Qt::white));
    EXPECT(lightTheme.rubberBandFill.alpha() == 56);
    EXPECT(lightTheme.iconSelectFill.red() == 0); // dark translucent plate in light mode
    EXPECT(lightTheme.iconSelectBorder.red() == 0); // dark hairline visible on white wallpaper

    const DesktopTheme darkTheme = ThemePaletteParser::buildTheme(
        true, Qt::white, QColor(0, 0, 0, 195), QColor("#fff59b"), QColor(), QColor(), QColor(), QColor(), QStringLiteral("test"));
    EXPECT(darkTheme.isDark);
    EXPECT(darkTheme.onAccentColor == QColor(0x14, 0x15, 0x1a));
    EXPECT(darkTheme.iconSelectFill.red() == 255); // light translucent plate in dark mode
}

void testRenameSelectionLength() {
    EXPECT(ThemePaletteParser::renameSelectionLength(QStringLiteral("report.pdf"), false) == 6);
    EXPECT(ThemePaletteParser::renameSelectionLength(QStringLiteral("archive.tar.gz"), false) == 11);
    EXPECT(ThemePaletteParser::renameSelectionLength(QStringLiteral(".bashrc"), false) == 7);
    EXPECT(ThemePaletteParser::renameSelectionLength(QStringLiteral("README"), false) == 6);
    EXPECT(ThemePaletteParser::renameSelectionLength(QStringLiteral("trailing."), false) == 9);
    EXPECT(ThemePaletteParser::renameSelectionLength(QStringLiteral("project.v2"), true) == 10);
    EXPECT(ThemePaletteParser::renameSelectionLength(QStringLiteral("深度学习.pdf"), false) == 4);
}

void testLabelBackdropRoundTrip() {
    using NoctaliaDesktop::LabelBackdropStyle;
    EXPECT(ThemePaletteParser::labelBackdropToString(LabelBackdropStyle::ScrimPill) == QLatin1String("scrim"));
    EXPECT(ThemePaletteParser::labelBackdropToString(LabelBackdropStyle::ThemePill) == QLatin1String("theme-pill"));
    EXPECT(ThemePaletteParser::labelBackdropToString(LabelBackdropStyle::Halo) == QLatin1String("halo"));
    EXPECT(ThemePaletteParser::labelBackdropFromString(QStringLiteral("scrim")) == LabelBackdropStyle::ScrimPill);
    EXPECT(ThemePaletteParser::labelBackdropFromString(QStringLiteral("theme-pill")) == LabelBackdropStyle::ThemePill);
    EXPECT(ThemePaletteParser::labelBackdropFromString(QStringLiteral("glass")) == LabelBackdropStyle::ThemePill);
    EXPECT(ThemePaletteParser::labelBackdropFromString(QStringLiteral("halo")) == LabelBackdropStyle::Halo);
    EXPECT(ThemePaletteParser::labelBackdropFromString(QStringLiteral("shadow")) == LabelBackdropStyle::Halo);
    EXPECT(ThemePaletteParser::labelBackdropFromString(QStringLiteral("unknown")) == LabelBackdropStyle::ScrimPill);
}

} // namespace

int main() {
    testFlatNoctaliaJson();
    testNestedBothVariantJson();
    testCamelCaseAndPywalFormats();
    testInvalidJsonRejected();
    testNoctaliaTomlModeParsing();
    testContrastAndBuildTheme();
    testRenameSelectionLength();
    testLabelBackdropRoundTrip();

    if(g_failures > 0) {
        std::cerr << g_failures << " theme test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All ThemePaletteParser tests passed.\n";
    return EXIT_SUCCESS;
}
