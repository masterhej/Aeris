#include "icons.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <span>

namespace aeris {
using namespace nuski::gfx;
using nuski::Color;
using nuski::ui::UiContext;

struct Pen {
    Painter &p;
    Vec2 origin;
    float scale;
    Rgba8 ink;
    void line(Vec2 a, Vec2 b) const {
        p.drawCapsule(origin + a * scale, origin + b * scale, .75f * scale, ink);
    }
    void box(float x, float y, float w, float h, float radius) const {
        p.strokeRoundedRect({origin.x + x * scale, origin.y + y * scale, w * scale, h * scale},
                            CornerRadii::uniform(radius * scale), 1.5f * scale, ink);
    }
};

void paintGlyph(Painter &p, UiContext &ctx, RectF area, Glyph glyph, Color color) {
    const auto r = ctx.physical(area);
    const float side = std::min(r.width, r.height);
    Pen pen{p, {r.x + (r.width - side) / 2, r.y + (r.height - side) / 2}, side / 20, ctx.rgba(color)};
    if (glyph == Glyph::Search) {
        pen.box(3, 3, 11, 11, 5.5f);
        pen.line({12, 12}, {18, 18});
    } else if (glyph == Glyph::Cards) {
        for (float y : {3, 12})
            for (float x : {3, 12})
                pen.box(x, y, 6, 6, 1);
    } else if (glyph == Glyph::Palette) {
        pen.box(2, 2, 16, 16, 8);
        for (Vec2 dot : {Vec2{7, 7}, Vec2{13, 7}, Vec2{7, 13}})
            pen.line(dot, dot + Vec2{.25f, 0});
    } else {
        const float step = glyph == Glyph::Compact ? 4 : 7;
        for (float y = 4; y < 18; y += step) {
            pen.line({3, y}, {5, y});
            pen.line({9, y}, {18, y});
        }
    }
}

void paintCopy(Painter &p, UiContext &ctx, Vec2 center, Color color) {
    Pen pen{p, center * ctx.scale, ctx.scale, ctx.rgba(color)};
    pen.box(-4, -3, 9, 11, 1.5f);
    pen.line({-7, 4}, {-7, -6});
    pen.line({-7, -6}, {2, -6});
}

void paintCheckmark(Painter &p, UiContext &ctx, Vec2 center, Color color, float progress) {
    const float scale = .75f + .25f * std::min(1.f, 6 * progress);
    Pen pen{p, center * ctx.scale, ctx.scale * scale, ctx.rgba(color)};
    pen.line({-6, 0}, {-2, 4});
    pen.line({-2, 4}, {7, -5});
}

static std::optional<MaskImage> arc(unsigned px, int index, bool badge) {
    constexpr float pi = std::numbers::pi_v<float>;
    const float start = badge ? -(index % 4) * pi / 2 : -pi / 2;
    const float sweep = badge ? -(20 + 12 * (index % 3)) * pi / 180 : index * pi / 30;
    const float stroke = px * (badge ? .05f : 2.f / 28);
    const float radius = (px - stroke) / 2;
    const int count = std::max(2, int(std::ceil(std::abs(sweep) * 10)));
    PathContour contour;
    for (int i = 0; i <= count; ++i) {
        float angle = start + sweep * i / count;
        contour.points.push_back({px * .5f + radius * std::cos(angle), px * .5f + radius * std::sin(angle)});
    }
    return Painter::rasterizePathToMask({&contour, 1}, px, px, {stroke, LineJoin::Round, LineCap::Round});
}

template <std::size_t Count> static std::span<AtlasRegion> arcHandles(std::uint64_t atlas, unsigned px) {
    struct Table {
        std::uint64_t atlas;
        unsigned px;
        std::array<AtlasRegion, Count> handles;
    };
    static thread_local std::array<Table, 6> tables{};
    static thread_local std::size_t next = 0;
    for (auto &table : tables)
        if (table.atlas == atlas && table.px == px)
            return table.handles;
    auto &table = tables[next];
    next = (next + 1) % tables.size();
    table = {atlas, px, {}};
    return table.handles;
}

static std::optional<AtlasRegion> arcRegion(UiContext &ctx, unsigned px, int index, bool badge) {
    const auto &atlas = ctx.glyphs.atlas;
    auto regions = badge ? arcHandles<12>(atlas.identity(), px) : arcHandles<60>(atlas.identity(), px);
    const int first = badge ? 0 : 1;
    auto &requested = regions[index - first];
    if (atlas.valid(requested))
        return requested;

    // Populate the finite set up front so countdown ticks never add masks.
    const auto prefix = (badge ? "badge:" : "ring:") + std::to_string(px) + ":";
    for (int i = 0; i < std::ssize(regions); ++i) {
        if (atlas.valid(regions[i]))
            continue;
        if (auto mask = arc(px, first + i, badge))
            regions[i] = ctx.glyphs.mask(prefix + std::to_string(first + i), *mask).value_or(AtlasRegion{});
    }
    if (!atlas.valid(requested))
        return {};
    return requested;
}

void paintRing(Painter &p, UiContext &ctx, RectF box, int remaining, int period) {
    if (box.empty())
        return;
    ctx.outline(p, box, ctx.theme.border, box.width / 2, 1.5f);
    if (period <= 0 || remaining <= 0)
        return;
    auto rect = ctx.physical(box);
    const unsigned px = std::clamp(std::lround(rect.width), 1L, 128L);
    const int step = std::clamp(int(std::lround(60. * remaining / period)), 1, 60);
    if (auto region = arcRegion(ctx, px, step, false))
        p.drawGlyph(rect, *region, ctx.rgba(ctx.theme.accent), Bilinear | PathMask);
}

void paintBadgeArc(Painter &p, UiContext &ctx, RectF box, std::uint8_t mark) {
    if (box.empty())
        return;
    auto rect = ctx.physical(box);
    const unsigned px = std::clamp(std::lround(rect.width), 1L, 128L);
    if (auto region = arcRegion(ctx, px, mark % 12, true))
        p.drawGlyph(rect, *region, {255, 255, 255, 170}, Bilinear | PathMask);
}
} // namespace aeris
