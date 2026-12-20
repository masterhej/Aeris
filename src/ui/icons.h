#pragma once
#include <nuski/ui/ui_context.h>

namespace aeris {
enum class Glyph { Search, List, Compact, Cards, Palette };
void paintGlyph(nuski::gfx::Painter &, nuski::ui::UiContext &, nuski::gfx::RectF, Glyph, nuski::Color);
void paintCopy(nuski::gfx::Painter &, nuski::ui::UiContext &, nuski::gfx::Vec2 center, nuski::Color);
void paintCheckmark(nuski::gfx::Painter &, nuski::ui::UiContext &, nuski::gfx::Vec2 center, nuski::Color,
                    float progress);
void paintRing(nuski::gfx::Painter &, nuski::ui::UiContext &, nuski::gfx::RectF, int remaining, int period);
void paintBadgeArc(nuski::gfx::Painter &, nuski::ui::UiContext &, nuski::gfx::RectF, std::uint8_t mark);
} // namespace aeris
