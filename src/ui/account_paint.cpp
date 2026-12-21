#include "account_view.h"
#include "appearance.h"
#include "brands.h"
#include "core/error.h"
#include "icons.h"
#include <algorithm>
#include <cmath>

namespace aeris {
using namespace nuski::ui;
using nuski::Color;
using nuski::gfx::FontFace;
using nuski::gfx::TextLayout;

struct RowGeometry {
    RectF panel, avatar, title, account, code, countdown;
};

static RowGeometry geometry(RectF row, AccountLayout layout, float line) {
    const bool cards = layout == AccountLayout::Cards;
    auto panel = cards ? inset(row, 4, 4) : inset(row, 0, 2);
    const auto cy = panel.y + panel.height / 2;
    const float size = layout == AccountLayout::Compact ? 28 : 36;
    RectF avatar{panel.x + 12, cards ? panel.y + 14 : cy - size / 2, size, size};
    const float left = avatar.right() + 12;
    float width = std::min(176.f, std::max(80.f, panel.width * .44f));
    width = std::min(width, std::max(0.f, panel.right() - 50 - left));
    RectF code = cards ? RectF{panel.x + 14, panel.bottom() - 61, std::max(0.f, panel.width - 64), 42}
                       : RectF{panel.right() - width - 50, cy - 22, width, 44};
    const float end = cards ? panel.right() - 14 : code.x - 10;
    RectF title{left, cards ? panel.y + 14 : cy - line, std::max(0.f, end - left), line};
    RectF account = title;
    account.y += line + 1;
    return {panel, avatar, title, account, code, {panel.right() - 40, code.y + code.height / 2 - 14, 28, 28}};
}

static bool brandAvatar(Painter &p, UiContext &ctx, RectF r, const AccountIdentity &badge) {
    if (badge.brand.empty())
        return false;
    const int size = int(r.width) - 8;
    const auto key = "brand:" + badge.brand + ":" + std::to_string(std::lround(size * ctx.scale));
    auto region = ctx.sprites.find(key);
    if (!region) {
        auto image = brandImage(badge.brand, size, ctx.scale);
        if (!image)
            return false;
        region = ctx.sprites.get(key, *image);
    }
    if (!region)
        return false;
    constexpr Color bg{232, 232, 232};
    ctx.fill(p, r, bg, r.width * .28f);
    auto rect = ctx.physical(r);
    float w = region->rect.width, h = region->rect.height;
    p.drawSprite({rect.x + (rect.width - w) / 2, rect.y + (rect.height - h) / 2, w, h}, *region);
    RectF dot{r.right() - 6, r.bottom() - 6, 8, 8};
    ctx.fill(p, dot, badge.color, 4);
    ctx.outline(p, dot, bg, 4);
    return true;
}

static void avatar(Painter &p, UiContext &ctx, RectF r, const AccountIdentity &badge) {
    if (brandAvatar(p, ctx, r, badge))
        return;
    ctx.fill(p, r, badge.color, r.width * .28f);
    ctx.text(p, inset(r, 2, 0), badge.letters, {255, 255, 255}, r.height * .36f, true);
    paintBadgeArc(p, ctx, inset(r, 3, 3), badge.mark);
}

static bool monoFamily(std::string_view family) {
    constexpr std::string_view names[] = {"Mono",        "Fira Code", "Cascadia Code", "Source Code Pro",
                                          "Inconsolata", "Hack",      "Consolas",      "Menlo",
                                          "Courier"};
    return std::ranges::any_of(names, [family](auto name) { return family.find(name) != family.npos; });
}

static std::optional<FontFace> systemMono() {
    for (const auto &font : nuski::gfx::discoverSystemFonts()) {
        if (font.names.italic || !monoFamily(font.names.family))
            continue;
        auto face = FontFace::loadFile(font.path, font.face_index);
        if (face && face->glyphId('0') && face->glyphId('W'))
            return face;
    }
    return {};
}

static void registerMono(UiContext &ctx) {
    if (ctx.monospaceFont())
        return;
    static const auto mono = systemMono();
    if (mono)
        ctx.setMonospaceFont(*mono);
}

static void drawOtp(Painter &p, UiContext &ctx, RectF r, std::string &code, Color ink) {
    const auto box = ctx.physical(r);
    if (box.empty())
        return;
    const auto &fonts = ctx.fontCollection(true);
    const auto m = fonts.primary().metrics();
    if (!m.units_per_em)
        return;
    if (code.size() % 2 == 0)
        code.insert(code.size() / 2, 1, ' ');
    // Shape sensitive text directly, bypassing UiContext's string-keyed text cache.
    float size = 19;
    auto run = TextLayout::shape(code, fonts, size, ctx.scale);
    while (run.width() > box.width && size > 9)
        run = TextLayout::shape(code, fonts, --size, ctx.scale);
    const float px = size * ctx.scale;
    const float baseline = box.y + (box.height + (m.ascent + m.descent) * px / m.units_per_em) / 2;
    p.pushClip(box);
    ctx.glyphs.draw(p, run, box.x + (box.width - float(run.width())) / 2, baseline, px, ink, true);
    p.popClip();
}

static void feedback(Painter &p, UiContext &ctx, RectF area, Color surface, float progress) {
    const Color ink = aeris::readableText(ctx.theme.success, surface);
    auto tint = ink;
    tint.a = std::uint8_t(std::lround(255 * .12 * (1 - progress)));
    ctx.fill(p, area, tint, 7);
    paintCheckmark(p, ctx, {area.right() - 10, area.y + area.height / 2}, ink, progress);
    area.width = std::max(0.f, area.width - 26);
    ctx.text(p, area, "Copied", ink, 15, true);
}

static void countdown(Painter &p, UiContext &ctx, RectF r, int remaining, int period, Color ink) {
    paintRing(p, ctx, r, remaining, period);
    auto label = std::to_string(remaining);
    float size = 12;
    while (size > 8 && ctx.width(label, size) > r.width - 4)
        --size;
    ctx.text(p, r, label, ink, size, true, false);
}

static Color rowBackground(const nuski::ThemeTokens &t, AccountLayout layout, bool selected, bool hovered) {
    const auto bg = layout == AccountLayout::Cards ? t.surface : t.window;
    if (selected)
        return blend(bg, t.accent, .14);
    return hovered ? blend(bg, t.accent, .07) : bg;
}

void AccountView::paintRow(Painter &p, UiContext &ctx, int row) const {
    const int source = model_.sourceRow(row);
    const auto entry = model_.entry(source);
    auto g = geometry(rowRect(row), layout_, lineHeight_);
    const auto &t = ctx.theme;
    const auto bg = rowBackground(t, layout_, row == current_, hovered && row == hover_);
    ctx.fill(p, g.panel, bg, 8);
    if (row == current_ && states.focused && ctx.focusVisible())
        ctx.outline(p, inset(g.panel, 1, 1), t.focusRing, 7);
    auto ink = aeris::readableText(t.text, bg);
    auto muted = aeris::readableText(t.textSecondary, bg);
    avatar(p, ctx, g.avatar, model_.identity(source));
    ctx.text(p, g.title, entry->issuer.empty() ? entry->account : entry->issuer, ink, 14);
    ctx.text(p, g.account, entry->account, muted, 13);
    try {
        auto code = model_.code(source);
        struct Erase {
            std::string &text;
            ~Erase() {
                wipe(text);
            }
        } erase{code.text};
        countdown(p, ctx, g.countdown, code.remaining, entry->period, muted);
        if (g.code.empty())
            return;
        if (copiedId_ == model_.entryId(source))
            return feedback(p, ctx, g.code, bg, progress_);
        paintCopy(p, ctx, {g.code.right() - 10, g.code.y + g.code.height / 2}, muted);
        g.code.width = std::max(0.f, g.code.width - 26);
        drawOtp(p, ctx, g.code, code.text, ink);
    } catch (const Error &) {
        // Keep the account visible if the clock cannot supply a valid OTP.
        return;
    }
}

void AccountView::paintInsertion(Painter &p, UiContext &ctx) const {
    const bool end = insertion_ == model_.visibleCount();
    const auto r = rowRect(insertion_ - int(end));
    RectF marker;
    if (layout_ == AccountLayout::Cards)
        marker = {end ? r.right() - 3 : r.x, r.y + 6, 3, r.height - 12};
    else
        marker = {r.x + 6, end ? r.bottom() - 3 : r.y, r.width - 12, 3};
    ctx.fill(p, marker, ctx.theme.accent, 1.5f);
}

void AccountView::paint(Painter &p, UiContext &ctx) {
    if (bounds.empty())
        return;
    if (model_.visibleCount())
        registerMono(ctx);
    const int cols = columns();
    const int first = int(offset() / rowHeight()) * cols;
    const int last =
        std::min(model_.visibleCount(), int(std::ceil((offset() + bounds.height) / rowHeight())) * cols);
    for (int row = first; row < last; ++row)
        paintRow(p, ctx, row);
    if (dragging_ && insertion_ >= 0)
        paintInsertion(p, ctx);
    if (current_ < 0 && states.focused && ctx.focusVisible())
        ctx.outline(p, inset(bounds, 1, 1), ctx.theme.focusRing, 7);
}
} // namespace aeris
