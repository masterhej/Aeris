#pragma once
#include <array>
#include <nuski/core/theme.h>
#include <string_view>

namespace nuski::window {
struct SystemThemeInfo;
}

namespace aeris {
struct AerisPalette {
    nuski::Color window, base, text, muted, accent;
    nuski::Color windowText{}, highlightedText{}, link{}, mid{}, alternateBase{};
};

using nuski::contrast;
nuski::Color blend(nuski::Color a, nuski::Color b, double amount);
nuski::Color readableText(nuski::Color text, nuski::Color surface);
std::array<std::string_view, 9> themeNames();
AerisPalette systemPaletteFrom(const nuski::window::SystemThemeInfo &info);
AerisPalette themePalette(std::string_view name, const AerisPalette &system);
nuski::ThemeTokens toNuskiThemeTokens(const AerisPalette &palette);
} // namespace aeris
