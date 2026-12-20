#include "appearance.h"
#include <algorithm>
#include <cmath>
#include <nuski/window/window.h>

namespace aeris {
using nuski::Color;

Color blend(Color a, Color b, double amount) {
    const auto t = std::isfinite(amount) ? std::clamp(amount, 0., 1.) : 0.;
    auto channel = [t](int x, int y) { return static_cast<std::uint8_t>(std::lround(x + (y - x) * t)); };
    return {channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b)};
}

Color readableText(Color text, Color surface) {
    return contrast(text, surface) >= 4.5 ? text : nuski::readableText(surface);
}

std::array<std::string_view, 9> themeNames() {
    return {"System", "Light", "Dark", "Midnight", "Ocean", "Forest", "Violet", "Rose", "Paper"};
}

static constexpr Color rgb(unsigned c) {
    return {std::uint8_t(c >> 16), std::uint8_t(c >> 8), std::uint8_t(c)};
}

AerisPalette themePalette(std::string_view name, const AerisPalette &system) {
    static constexpr AerisPalette seeds[] = {
        {rgb(0xf4f6f9), rgb(0xffffff), rgb(0x172332), rgb(0x526174), rgb(0x1767c5)},
        {rgb(0x191d24), rgb(0x222832), rgb(0xedf1f7), rgb(0xa9b4c5), rgb(0x89b8ff)},
        {rgb(0x0c111c), rgb(0x121b2a), rgb(0xe8effb), rgb(0xa1b2cc), rgb(0x70d8ed)},
        {rgb(0x102737), rgb(0x183344), rgb(0xe5f6ff), rgb(0xa6c4d4), rgb(0x7bdfeb)},
        {rgb(0x142a25), rgb(0x1e3931), rgb(0xe7f5ed), rgb(0xaecbbb), rgb(0x8fe1b4)},
        {rgb(0x241e34), rgb(0x302842), rgb(0xf3edff), rgb(0xc2b4d8), rgb(0xccb3ff)},
        {rgb(0xf8f0f3), rgb(0xfffafd), rgb(0x432438), rgb(0x745166), rgb(0xa52b68)},
        {rgb(0xf2eddf), rgb(0xfcf9ef), rgb(0x3b3528), rgb(0x6c604b), rgb(0x7c5d29)}};
    const auto names = themeNames();
    const auto it = std::find(names.begin() + 1, names.end(), name);
    auto p = it == names.end() ? system : seeds[it - names.begin() - 1];
    p.text = aeris::readableText(p.text, p.base);
    p.windowText = aeris::readableText(p.text, p.window);
    p.muted = aeris::readableText(p.muted, p.base);
    p.highlightedText = aeris::readableText({255, 255, 255}, p.accent);
    p.link = aeris::readableText(p.accent, p.base);
    p.mid = blend(p.base, p.text, .17);
    p.alternateBase = blend(p.base, p.text, .035);
    return p;
}

AerisPalette systemPaletteFrom(const nuski::window::SystemThemeInfo &info) {
    return themePalette("System", {info.windowBg, info.surfaceBg, info.text, info.muted, info.accent});
}

nuski::ThemeTokens toNuskiThemeTokens(const AerisPalette &p) {
    return nuski::themeTokensFromPalette(
        {nuski::relativeLuminance(p.base) < .18, p.window, p.base, p.text, p.muted, p.accent});
}
} // namespace aeris
