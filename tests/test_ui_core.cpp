#include "check.h"
#include "core/paths.h"
#include "ui/account_view.h"
#include "ui/appearance.h"
#include "ui/brands.h"
#include "ui/clipboard.h"
#include "ui/icons.h"
#include <algorithm>
#include <chrono>
#include <limits>
#include <nuski/gfx/software_backend.h>
#include <set>
#include <zip.h>

namespace {
using namespace aeris;
using namespace std::chrono_literals;
using nuski::Color;
using nuski::core::JsonValue;

static EntryPtr account(std::string issuer = "GitHub", std::string label = "alex", int digits = 6,
                        int period = 30) {
    return std::make_shared<Entry>(std::move(issuer), std::move(label), toBytes("12345678901234567890"),
                                   "SHA1", digits, period);
}

AERIS_TEST(themes) {
    const std::array<std::string_view, 9> names{"System", "Light",  "Dark", "Midnight", "Ocean",
                                                "Forest", "Violet", "Rose", "Paper"};
    AERIS_EQ(themeNames(), names);
    nuski::window::SystemThemeInfo info;
    info.windowBg = info.surfaceBg = info.text = info.muted = info.accent = Color{};
    auto system = systemPaletteFrom(info);
    for (auto name : names) {
        auto p = themePalette(name, system);
        AERIS_CHECK(contrast(p.text, p.base) >= 4.5);
        AERIS_CHECK(contrast(p.muted, p.base) >= 4.5);
        AERIS_CHECK(contrast(p.windowText, p.window) >= 4.5);
        AERIS_CHECK(contrast(p.highlightedText, p.accent) >= 4.5);
        AERIS_CHECK(contrast(p.link, p.base) >= 4.5);
        auto t = toNuskiThemeTokens(p);
        AERIS_CHECK(contrast(t.text, t.surface) >= 4.5);
        AERIS_CHECK(contrast(t.textSecondary, t.surface) >= 4.5);
        AERIS_CHECK(contrast(t.onAccent, t.accent) >= 4.5);
        AERIS_CHECK(contrast(t.onSelection, t.selection) >= 4.5);
    }
    AERIS_EQ(themePalette("Light", system).accent, (Color{23, 103, 197}));
    AERIS_EQ(themePalette("Paper", system).window, (Color{242, 237, 223}));
    AERIS_EQ(blend(Color{}, Color{255, 255, 255}, .5), (Color{128, 128, 128}));
    for (double amount : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
        AERIS_EQ(blend(Color{}, Color{255, 255, 255}, amount), Color{});
}

AERIS_TEST(identity) {
    auto first = accountIdentity("GitHub", "alex");
    AERIS_EQ(first.letters, "GH");
    AERIS_EQ(first.color, (Color{98, 112, 37}));
    AERIS_EQ(first.mark, 70);
    AERIS_EQ(accountIdentity("GitHub", "alex").color, first.color);
    AERIS_CHECK(accountIdentity("Git", "Hubalex").color != first.color);
    AERIS_CHECK(contrast(first.color, {255, 255, 255}) >= 4.5);
    AERIS_EQ(accountIdentity("  alpha_name-last ", "").letters, "AL");
    AERIS_EQ(accountIdentity("", "one@example.com").letters, "OC");
    AERIS_EQ(accountIdentity("e\u0301lan　日本", "").letters, "E\u0301日");
    AERIS_EQ(accountIdentity("👩‍💻 alpha", "").letters, "👩‍💻A");
    AERIS_EQ(accountIdentity("école Жизнь", "").letters, "ÉЖ");
    AERIS_EQ(accountIdentity("česká banka", "").letters, "ČB");
    AERIS_EQ(accountIdentity("ǹame ǟ", "").letters, "ǸǞ");
    AERIS_EQ(accountIdentity("άθήνα", "").letters, "Ά");
    AERIS_EQ(accountIdentity("έ ή", "").letters, "ΈΉ");
    AERIS_EQ(accountIdentity("ί ό", "").letters, "ΊΌ");
    AERIS_EQ(accountIdentity("ύ ώ", "").letters, "ΎΏ");
    AERIS_EQ(accountIdentity("σ ς", "").letters, "ΣΣ");
    AERIS_EQ(accountIdentity("ΐ ΰ", "").letters, "Ϊ\u0301Ϋ\u0301");
    AERIS_EQ(accountIdentity(" ._-@ ", "").letters, "?");
}

AERIS_TEST(malformed_utf8) {
    constexpr std::string_view invalid = "\xff";
    AERIS_EQ(accountIdentity(invalid, "alex").letters, "?");
    AERIS_EQ(accountIdentity("", invalid).letters, "?");
    AERIS_CHECK(normalizedBrandName(invalid).empty());
    AERIS_CHECK(brandIdentifier(invalid).empty());
    AccountModel model;
    model.replace({account(), account("Example")});
    model.setFilter("Example");
    model.setFilter(invalid);
    AERIS_EQ(model.visibleCount(), 1);
    AERIS_EQ(model.sourceRow(0), 1);
    model.setFilter("");
    AERIS_EQ(model.visibleCount(), 2);
}

AERIS_TEST(brand_matching) {
    AERIS_EQ(normalizedBrandName("　Stra_ße-\u00a0\u202fΣ"), "strasseσ");
    AERIS_EQ(brandIdentifier("git HUB"), "github");
    AERIS_EQ(brandIdentifier("github.com"), "github");
    AERIS_EQ(brandIdentifier("AWS"), "amazon-web-services");
    AERIS_EQ(brandIdentifier("ProtonMail"), "proton-mail");
    AERIS_EQ(brandIdentifier("unrelated", true), "steam");
    AERIS_CHECK(brandIdentifier("github.com.evil.test").empty());
    AERIS_CHECK(brandIdentifier("My GitHub account").empty());
    BrandCatalog catalog(
        {JsonValue::Object{{"id", "one"}, {"name", "same-name"}},
         JsonValue::Object{{"id", "two"}, {"aliases", JsonValue::Array{"same name", "other"}}},
         JsonValue::Object{{"id", "one"}, {"name", "same_name"}}});
    AERIS_CHECK(catalog.match("Same Name").empty());
    AERIS_EQ(catalog.match("other"), "two");
    AERIS_EQ(catalog.match("one"), "one");
}

AERIS_TEST(brand_cache) {
    BrandStore store(paths::findBrandsPak());
    AERIS_CHECK(!store.image("../github", 28, 1));
    AERIS_CHECK(!store.image("github", 28, 0));
    AERIS_CHECK(!store.image("github", 28, std::numeric_limits<double>::infinity()));
    AERIS_CHECK(!store.image("unknown-no-asset", 28, 1));
    AERIS_CHECK(!store.image("unknown-no-asset", 28, 2));
    AERIS_EQ(store.cachedBytes(), 0u);
    auto a = store.image("github", 1024, 1);
    auto b = store.image("google", 1024, 1);
    AERIS_CHECK(a && b);
    AERIS_EQ(store.cachedBytes(), 8u * 1024 * 1024);
    AERIS_EQ(a, store.image("github", 512, 2));
    AERIS_CHECK(store.image("microsoft", 1024, 1));
    AERIS_EQ(a, store.image("github", 1024, 1));
    AERIS_CHECK(b != store.image("google", 1024, 1));
    AERIS_EQ(store.cachedBytes(), BrandStore::capacity);
}

static Bytes member(zip_t *zip, const std::string &name) {
    zip_stat_t st{};
    AERIS_EQ(zip_stat(zip, name.c_str(), 0, &st), 0);
    AERIS_CHECK(st.size > 0 && st.size <= 1024 * 1024);
    std::unique_ptr<zip_file_t, decltype(&zip_fclose)> file(zip_fopen(zip, name.c_str(), 0), zip_fclose);
    AERIS_CHECK(file);
    Bytes data(st.size);
    AERIS_EQ(zip_fread(file.get(), data.data(), data.size()), static_cast<zip_int64_t>(data.size()));
    return data;
}

static void verifyAsset(zip_t *zip, const std::string &id, const std::string &digest) {
    auto png = member(zip, id + ".png");
    AERIS_EQ(crypto::toHex(crypto::hash(png)), digest);
    AERIS_CHECK(png.size() > 25);
    AERIS_EQ(png[25], 6); // IHDR truecolor with alpha
    // Inspect both big-endian IHDR dimensions before the store decodes the asset.
    for (int offset : {16, 20}) {
        AERIS_EQ(png[offset] | png[offset + 1] | png[offset + 2], 0);
        AERIS_CHECK(png[offset + 3] > 0 && png[offset + 3] <= 128);
    }
    auto scaled = brandImage(id, 28, 2);
    AERIS_CHECK(scaled);
    AERIS_EQ(scaled->pixels.size(), 4 * scaled->width * scaled->height);
    AERIS_EQ(std::max(scaled->width, scaled->height), 56u);
}

AERIS_TEST(brand_archive) {
    auto path = paths::findBrandsPak().u8string();
    std::unique_ptr<zip_t, decltype(&zip_discard)> zip(
        zip_open(reinterpret_cast<const char *>(path.c_str()), ZIP_RDONLY, nullptr), zip_discard);
    AERIS_CHECK(zip);
    auto json = JsonValue::parse(asStringView(member(zip.get(), "catalog.json")));
    AERIS_CHECK(json && json->getIf<JsonValue::Object>());
    auto icons = json->getIf<JsonValue::Object>()->at("icons").getIf<JsonValue::Array>();
    AERIS_CHECK(icons);
    AERIS_EQ(icons->size(), 2964u);
    std::set<std::string> ids;
    for (const auto &item : *icons) {
        auto row = item.getIf<JsonValue::Object>();
        AERIS_CHECK(row);
        auto id = row->at("id").getIf<std::string>();
        auto digest = row->at("sha256").getIf<std::string>();
        AERIS_CHECK(id && digest && ids.insert(*id).second);
        verifyAsset(zip.get(), *id, *digest);
    }
}

struct Clipboard final : ClipboardBackend {
    Token generation = 0;
    std::string text;
    std::optional<Token> setText(std::string_view s) override {
        text = s;
        return ++generation;
    }
    bool owns(Token token) const override {
        return token == generation;
    }
    void clearIfOwned(Token token) override {
        if (owns(token)) {
            text.clear();
            ++generation;
        }
    }
};

AERIS_TEST(clipboard_boundary_and_ownership) {
    Clipboard backend;
    auto entry = account();
    std::int64_t now = 59;
    {
        CodeClipboard codes(backend, [&] { return now; });
        codes.copy(*entry);
        AERIS_EQ(backend.text, "287082");
        now = 60;
        codes.copy(*entry);
        AERIS_EQ(backend.text, "359152");
        AERIS_CHECK(codes.owns());
        backend.setText("359152");
        AERIS_CHECK(!codes.owns());
        codes.clear();
        AERIS_EQ(backend.text, "359152");
        codes.copy(*entry);
        backend.setText("external");
    }
    AERIS_EQ(backend.text, "external");
}

AERIS_TEST(headless_window_clipboard) {
    auto window = nuski::window::Window::createHeadless({});
    AERIS_CHECK(window);
    WindowClipboardBackend backend(window.get());
    std::int64_t now = 0;
    CodeClipboard codes(backend, [] { return 59; }, [&] { return now; }, [] { return 0; });
    codes.copy(*account());
    AERIS_EQ(window->clipboardText(), "287082");
    AERIS_CHECK(codes.owns());
    codes.clear();
    AERIS_CHECK(window->clipboardText().empty());
    AERIS_CHECK(!codes.owns());

    codes.copy(*account());
    now = 29999;
    codes.tick();
    AERIS_CHECK(codes.owns());
    ++now;
    codes.tick();
    AERIS_CHECK(window->clipboardText().empty());
    AERIS_CHECK(!codes.owns());

    codes.copy(*account());
    AERIS_CHECK(codes.owns());
    const auto code = window->clipboardText();
    window->setClipboardText(code);
    AERIS_CHECK(!codes.owns());
    codes.clear();
    AERIS_EQ(window->clipboardText(), code);
}

AERIS_TEST(clipboard_expiry) {
    Clipboard backend;
    std::int64_t mono = 10, wall = 100000;
    auto entry = account();
    {
        CodeClipboard codes(backend, [] { return 59; }, [&] { return mono; }, [&] { return wall; });
        codes.copy(*entry);
        mono += 29999;
        wall -= 100;
        codes.tick();
        AERIS_CHECK(codes.owns());
        ++mono;
        codes.tick();
        AERIS_CHECK(backend.text.empty());
        codes.copy(*entry);
        wall += 29999;
        codes.tick();
        AERIS_CHECK(codes.owns());
        ++wall;
        codes.tick();
        AERIS_CHECK(backend.text.empty());
        codes.copy(*entry);
        mono += 20000;
        codes.copy(*entry);
        mono += 10000;
        codes.tick();
        AERIS_CHECK(codes.owns());
    }
    AERIS_CHECK(backend.text.empty());
}

AERIS_TEST(model_rollover_filter) {
    int now = 59;
    AccountModel model([&] { return now; });
    Entries entries{account()};
    for (int i = 1; i < 1000; ++i)
        entries.push_back(account(i % 2 ? "École Αθήνα" : "Straße 東京", "Пользователь" + std::to_string(i)));
    model.replace(entries);
    AERIS_EQ(model.identity(0).brand, "github");
    AERIS_EQ(model.code(0).remaining, 1);
    AERIS_EQ(model.code(0).text, "287082");
    now = 60;
    AERIS_EQ(model.code(0).remaining, 30);
    AERIS_EQ(model.code(0).text, "359152");
    auto start = std::chrono::steady_clock::now();
    model.setFilter("ÉCOLE αθ");
    AERIS_CHECK(std::chrono::steady_clock::now() - start < 50ms);
    AERIS_EQ(model.visibleCount(), 500);
    model.setFilter("STRASSE");
    AERIS_EQ(model.visibleCount(), 499);
    model.setFilter("пОЛЬЗОВАТЕЛЬ999");
    AERIS_EQ(model.visibleCount(), 1);
    AERIS_EQ(model.sourceRow(0), 999);
    auto id = model.entryId(999);
    model.replace({account()});
    AERIS_CHECK(model.entryId(0) > id);
    AERIS_EQ(model.visibleCount(), 0);
    AERIS_CHECK(!model.mapVisibleReorder(0, 0));
}

AERIS_TEST(filtered_moves) {
    AccountModel model;
    Entries items{account("a"), account("find1"), account("b"), account("find2"),
                  account("c"), account("find3"), account("d")};
    model.replace(items);
    auto id = model.entryId(1);
    model.setFilter("find");
    AERIS_CHECK(!model.mapVisibleReorder(0, 1));
    AERIS_CHECK(!model.mapVisibleReorder(1, 1));
    AERIS_CHECK(!model.mapVisibleReorder(2, 3));
    AERIS_CHECK(!model.mapVisibleReorder(-1, 3));
    AERIS_CHECK(!model.mapVisibleReorder(0, 4));
    AERIS_CHECK(!model.mapVisibleReorder(3, 0));
    AERIS_EQ(model.mapVisibleReorder(0, 2), (AccountMove{1, 4}));
    AERIS_EQ(model.mapVisibleReorder(2, 0), (AccountMove{5, 1}));
    AERIS_EQ(model.mapVisibleReorder(0, 3), (AccountMove{1, 5}));
    Entries expected{items[0], items[2], items[3], items[4], items[5], items[1], items[6]};
    AERIS_EQ(model.reordered(1, 5), expected);
    AERIS_EQ(model.entry(1), items[1]);
    AERIS_CHECK(model.moveRow(1, 5));
    AERIS_EQ(model.entryId(5), id);
    AERIS_EQ(model.visibleRowForId(id), 2);
    AERIS_EQ(model.visibleRow(5), 2);
    AERIS_EQ(model.sourceRow(0), 2);
    AERIS_CHECK(model.reordered(1, 1).empty());
    AERIS_CHECK(!model.moveRow(0, 7));
}

static nuski::gfx::FontFace loadFace() {
    if (auto font = nuski::gfx::defaultSystemFont())
        if (auto result = nuski::gfx::FontFace::loadFile(font->path, font->face_index))
            return *result;
    auto fallback = nuski::gfx::FontFace::loadFile(aeris::paths::executableDir() / "test_sans.ttf");
    AERIS_CHECK(fallback);
    return *fallback;
}

static const nuski::gfx::FontFace& face() {
    static const auto cached = loadFace();
    return cached;
}

struct Scene {
    int now = 59, reads = 0;
    AccountModel model{[this] {
        ++reads;
        return now;
    }};
    nuski::HeadlessEventLoop loop;
    nuski::ui::UiContext ctx{face(), nuski::themeTokens(), &loop};
    AccountView view{model};
    nuski::gfx::DrawList list;
    int copies = 0, selection = -1;
    std::vector<std::pair<int, int>> moves;

    Scene() {
        Entries entries{
            account("GitHub", "Work", 10, 60), account("Example account", "alice", 8, 60),
            std::make_shared<Entry>("Games", "bob", Bytes{1, 2, 3}, "SHA1", 5, 30, TokenType::Steam)};
        for (int i = 0; i < 30; ++i)
            entries.push_back(account("Local", "User " + std::to_string(i)));
        model.replace(std::move(entries));
        view.keep(view.activated.connect([this](int row) {
            ++copies;
            view.animateCopy(row);
        }));
        view.keep(view.selectionChanged.connect([this](int row) { selection = row; }));
        view.keep(view.moveRequested.connect([this](int s, int d) { moves.emplace_back(s, d); }));
        frame();
    }
    void frame(float width = 480, float scale = 1, float height = 360) {
        reads = 0;
        ctx.RenderFrame(view, list, width, height, scale);
    }
    void input(nuski::window::InputEvent e) {
        ctx.dispatch(view, e);
    }
    void button(bool down, float x, float y) {
        input(nuski::window::PointerButtonEvent{x, y, nuski::window::MouseButton::Left, down});
    }
    void move(float x, float y) {
        input(nuski::window::PointerMoveEvent{x, y});
    }
    void key(nuski::window::Key k, std::uint8_t mods = nuski::window::ModNone) {
        nuski::window::KeyEvent event;
        event.key = k;
        event.mods = mods;
        event.pressed = true;
        input(event);
    }
    void advance(std::chrono::milliseconds elapsed) {
        loop.advance(elapsed);
        loop.runOnce();
    }
};

static bool hasKind(const Scene &s, nuski::gfx::PrimKind kind) {
    return std::ranges::any_of(s.list.prims(),
                               [kind](const auto &prim) { return prim.kind == std::uint8_t(kind); });
}

AERIS_TEST(headless_themes_and_layouts) {
    Scene s;
    AERIS_CHECK(s.view.sensitiveData);
    nuski::gfx::SoftwareBackend renderer;
    AERIS_CHECK(renderer.resize(480, 360));
    std::set<std::uint64_t> frames;
    for (auto theme : themeNames()) {
        s.ctx.theme = toNuskiThemeTokens(themePalette(theme, {}));
        for (auto layout : {AccountLayout::List, AccountLayout::Compact, AccountLayout::Cards}) {
            s.view.setAccountLayout(layout);
            s.frame();
            AERIS_EQ(s.reads, int(std::ceil(360 / s.view.rowHeight())));
            AERIS_EQ(s.view.columns(), 1);
            AERIS_CHECK(hasKind(s, nuski::gfx::PrimKind::SpriteRgba));
            AERIS_CHECK(hasKind(s, nuski::gfx::PrimKind::GlyphMask));
            AERIS_CHECK(hasKind(s, nuski::gfx::PrimKind::Capsule));
            renderer.render(s.list, s.ctx.glyphs.atlas, s.ctx.sprites.atlas);
            frames.insert(renderer.frameDigest());
        }
    }
    AERIS_EQ(frames.size(), 27u);
    AERIS_EQ(s.ctx.glyphs.allocationFailures, 0u);
    s.frame(550, 2);
    AERIS_EQ(s.view.columns(), 2);
    AERIS_EQ(s.view.rowRect(1).x, 270.f);
    AERIS_EQ(s.view.indexAt(275, 5), 1);
    AERIS_CHECK(s.view.rowHeight() >= 144);
    AERIS_EQ(s.ctx.glyphs.allocationFailures, 0u);
}

AERIS_TEST(narrow_and_empty_viewports) {
    Scene s;
    nuski::gfx::SoftwareBackend renderer;
    AERIS_CHECK(renderer.resize(80, 360));
    for (auto layout : {AccountLayout::List, AccountLayout::Compact, AccountLayout::Cards}) {
        s.view.setAccountLayout(layout);
        s.frame(80);
        AERIS_CHECK(s.reads > 0);
        renderer.render(s.list, s.ctx.glyphs.atlas, s.ctx.sprites.atlas);
        s.view.animateCopy(0);
        s.frame(80);
        renderer.render(s.list, s.ctx.glyphs.atlas, s.ctx.sprites.atlas);
        s.frame(0, 1, 0);
        AERIS_EQ(s.reads, 0);
        AERIS_EQ(s.view.indexAt(0, 0), -1);
    }
    AERIS_EQ(s.ctx.glyphs.allocationFailures, 0u);
}

AERIS_TEST(otp_font_and_clock_recovery) {
    Scene s;
    nuski::ui::UiContext ctx{face()};
    const auto revision = ctx.glyphs.fonts.revision();
    s.now = -1;
    s.reads = 0;
    ctx.RenderFrame(s.view, s.list, 480, 360);
    AERIS_CHECK(s.reads > 0);
    AERIS_CHECK(hasKind(s, nuski::gfx::PrimKind::GlyphMask));
    AERIS_CHECK(!hasKind(s, nuski::gfx::PrimKind::Capsule));
    s.now = 0;
    ctx.RenderFrame(s.view, s.list, 480, 360);
    AERIS_CHECK(hasKind(s, nuski::gfx::PrimKind::Capsule));
    AERIS_EQ(ctx.glyphs.fonts.revision(), revision);
}

AERIS_TEST(reduced_motion_feedback) {
    Scene s;
    s.ctx.reducedMotion = true;
    s.view.animateCopy(0);
    s.advance(1099ms);
    s.frame();
    AERIS_CHECK(s.view.copyFeedbackActive());
    s.view.animateCopy(1);
    s.advance(1099ms);
    AERIS_CHECK(s.view.copyFeedbackActive());
    s.advance(1ms);
    AERIS_CHECK(!s.view.copyFeedbackActive());
    s.view.animateCopy(0);
    s.view.clearFeedback();
    AERIS_CHECK(!s.view.copyFeedbackActive());
}

static void checkFocusOutline(Scene &s, nuski::gfx::RectF expected = {}) {
    s.ctx.theme.focusRing = {17, 93, 151};
    s.frame();
    int outlines = 0;
    for (const auto &prim : s.list.prims()) {
        if (prim.kind != std::uint8_t(nuski::gfx::PrimKind::RoundedRect) ||
            prim.aux_rgba != s.ctx.theme.focusRing.rgba8())
            continue;
        ++outlines;
        AERIS_CHECK(prim.x0 > expected.x && prim.x1 < expected.right());
        AERIS_CHECK(prim.y0 > expected.y && prim.y1 < expected.bottom());
    }
    AERIS_EQ(outlines, expected.empty() ? 0 : 1);
}

AERIS_TEST(account_focus_modality) {
    using nuski::ui::FocusReason;
    using nuski::window::Key;
    Scene s;
    AERIS_EQ(s.view.focusVisual, nuski::ui::FocusVisual::Custom);
    s.ctx.focus(&s.view, FocusReason::Keyboard);
    AERIS_EQ(s.view.currentRow(), -1);
    checkFocusOutline(s, s.view.bounds);
    s.button(true, 25, 24);
    s.button(false, 25, 24);
    AERIS_CHECK(s.view.states.focused && !s.ctx.focusVisible());
    AERIS_EQ(s.selection, 0);
    checkFocusOutline(s);
    s.key(Key::Down);
    AERIS_CHECK(s.ctx.focusVisible());
    AERIS_EQ(s.selection, 1);
    checkFocusOutline(s, s.view.rowRect(1));
    s.ctx.focus(nullptr);
    checkFocusOutline(s);
    s.model.replace({});
    s.ctx.focus(&s.view, FocusReason::Keyboard);
    checkFocusOutline(s, s.view.bounds);
}

AERIS_TEST(account_navigation_modality) {
    using nuski::window::Key;
    Scene s;
    for (auto key :
         {Key::Up, Key::Down, Key::Left, Key::Right, Key::Home, Key::End, Key::PageUp, Key::PageDown}) {
        s.ctx.focus(&s.view, nuski::ui::FocusReason::Pointer);
        s.view.setCurrentRow(1);
        s.key(key);
        AERIS_CHECK(s.ctx.focusVisible());
    }
    s.ctx.setFocusVisible(false);
    s.key(Key::Up, nuski::window::ModCtrl);
    AERIS_CHECK(!s.ctx.focusVisible());
}

AERIS_TEST(keyboard_navigation) {
    using nuski::window::Key;
    Scene s;
    s.key(Key::End);
    AERIS_EQ(s.selection, s.model.visibleCount() - 1);
    AERIS_EQ(s.view.offset(), s.view.maximum());
    s.key(Key::Up);
    AERIS_EQ(s.selection, s.model.visibleCount() - 2);
    s.key(Key::Home);
    AERIS_EQ(s.selection, 0);
    AERIS_EQ(s.view.offset(), 0.f);
    s.key(Key::PageDown);
    AERIS_EQ(s.view.offset(), 360.f);
    s.key(Key::PageUp);
    AERIS_EQ(s.view.offset(), 0.f);
    s.view.setAccountLayout(AccountLayout::Cards);
    s.frame(600);
    AERIS_EQ(s.view.columns(), 2);
    s.key(Key::Right);
    AERIS_EQ(s.selection, 1);
    s.key(Key::Down);
    AERIS_EQ(s.selection, 3);
    s.key(Key::Left);
    AERIS_EQ(s.selection, 2);
    s.key(Key::Up);
    AERIS_EQ(s.selection, 0);
    s.key(Key::Return, nuski::window::ModCtrl);
    s.key(Key::Return, nuski::window::ModShift);
    AERIS_EQ(s.copies, 0);
    s.key(Key::Return);
    AERIS_EQ(s.copies, 1);
}

AERIS_TEST(click_keyboard_animation) {
    Scene s;
    s.button(true, 25, 24);
    s.move(32, 24);
    s.button(false, 32, 24);
    AERIS_EQ(s.copies, 1);
    AERIS_EQ(s.selection, 0);
    AERIS_CHECK(s.view.copyFeedbackActive());
    s.advance(1099ms);
    s.frame();
    AERIS_CHECK(s.view.copyFeedbackActive());
    s.loop.advance(1ms);
    s.ctx.animator()->tick();
    AERIS_CHECK(!s.view.copyFeedbackActive());
    s.key(nuski::window::Key::Down);
    AERIS_EQ(s.selection, 1);
    s.key(nuski::window::Key::Return);
    AERIS_EQ(s.copies, 2);
    s.model.moveRow(1, 4);
    AERIS_EQ(s.selection, 4);
    s.model.setFilter("no matching row");
    AERIS_EQ(s.selection, -1);
    AERIS_CHECK(!s.view.copyFeedbackActive());
}

AERIS_TEST(drag_threshold_and_cancellation) {
    Scene s;
    AERIS_CHECK(!s.view.onPointer({20, 20, nuski::window::MouseButton::Left, false}, s.ctx));
    s.button(true, 20, 20);
    s.move(28, 20);
    s.button(false, 20, 20);
    AERIS_EQ(s.copies, 0);
    AERIS_CHECK(s.moves.empty());
    const float y = s.view.rowHeight() * 2.8f;
    s.button(true, 20, 20);
    s.move(20, y);
    s.button(false, 20, y);
    AERIS_EQ(s.moves.size(), 1u);
    AERIS_EQ(s.moves.front(), (std::pair{0, 3}));
    s.button(true, 20, 20);
    s.move(20, y);
    s.key(nuski::window::Key::Escape);
    s.button(false, 20, y);
    s.button(true, 20, 20);
    s.move(20, y);
    s.input(nuski::window::FocusEvent{false});
    s.button(false, 20, y);
    s.button(true, 20, 20);
    s.move(20, y);
    s.button(false, 481, y);
    s.button(true, 20, 20);
    s.move(20, y);
    s.view.setAccountLayout(AccountLayout::Compact);
    s.button(false, 20, y);
    s.view.setReorderingEnabled(false);
    s.button(true, 20, 20);
    s.move(20, y);
    s.button(false, 20, 20);
    AERIS_EQ(s.moves.size(), 1u);
    AERIS_EQ(s.copies, 0);
}

AERIS_TEST(autoscroll_and_cards) {
    Scene s;
    s.button(true, 30, 30);
    s.move(30, 350);
    s.advance(39ms);
    AERIS_EQ(s.view.offset(), 0.f);
    s.advance(1ms);
    AERIS_EQ(s.view.offset(), 16.f);
    s.move(30, 5);
    s.advance(40ms);
    AERIS_EQ(s.view.offset(), 0.f);
    s.button(false, 30, 5);
    s.model.replace({account(), account("Example")});
    s.view.setAccountLayout(AccountLayout::Cards);
    s.frame(600);
    s.button(true, 30, 30);
    s.move(550, 30);
    s.frame(600);
    auto right = s.view.rowRect(1).right();
    AERIS_CHECK(std::ranges::any_of(s.list.prims(), [right](const auto &prim) {
        return prim.x1 == right && prim.x0 == right - 3 && prim.y1 - prim.y0 > 100;
    }));
    s.button(false, 550, 30);
    AERIS_EQ(s.moves.size(), 1u);
    AERIS_EQ(s.moves.front(), (std::pair{0, 2}));
    AERIS_EQ(s.copies, 0);
}

AERIS_TEST(alternating_badge_sizes) {
    nuski::ui::UiContext ctx{face()};
    nuski::gfx::DrawList list;
    nuski::gfx::Painter p(list);
    paintRing(p, ctx, {}, 1, 30);
    paintBadgeArc(p, ctx, {}, 0);
    AERIS_CHECK(list.prims().empty());
    auto draw = [&](int mark) {
        for (float size : {30.f, 22.f})
            paintBadgeArc(p, ctx, {0, 0, size, size}, mark);
    };
    draw(0);
    const auto &atlas = ctx.glyphs.atlas;
    const auto serial = atlas.pageMutationSerial(0);
    std::set<std::pair<float, float>> origins;
    for (int i = 0; i < 120; ++i) {
        list.clear();
        draw(i);
        AERIS_EQ(list.prims().size(), 2u);
        for (const auto &prim : list.prims())
            origins.emplace(prim.p0, prim.p1);
    }
    AERIS_EQ(origins.size(), 24u);
    AERIS_EQ(atlas.pageMutationSerial(0), serial);
    AERIS_EQ(atlas.pageCount(), 1u);
    AERIS_EQ(ctx.glyphs.allocationFailures, 0u);
}

AERIS_TEST(icons_and_atlas) {
    Scene s;
    nuski::gfx::Painter p(s.list);
    for (auto glyph : {Glyph::Search, Glyph::List, Glyph::Compact, Glyph::Cards, Glyph::Palette}) {
        auto before = s.list.prims().size();
        paintGlyph(p, s.ctx, {0, 0, 20, 20}, glyph, s.ctx.theme.text);
        AERIS_CHECK(s.list.prims().size() > before);
    }
    auto &atlas = s.ctx.glyphs.atlas;
    paintBadgeArc(p, s.ctx, {5, 5, 30, 30}, 0);
    AERIS_EQ(s.ctx.glyphs.allocationFailures, 0u);
    auto serial = atlas.pageMutationSerial(0);
    s.list.clear();
    for (int i = 1; i <= 60; ++i) {
        paintRing(p, s.ctx, {float(i), 10, 28, 28}, i, 60);
        paintBadgeArc(p, s.ctx, {float(i), 0, 30, 30}, i);
        paintCheckmark(p, s.ctx, {5, 5}, s.ctx.theme.success, i / 60.f);
    }
    // A stable serial alone would also pass if the masks were never drawn.
    std::set<std::pair<float, float>> origins;
    for (const auto &prim : s.list.prims())
        if (prim.flags & nuski::gfx::PathMask)
            origins.emplace(prim.p0, prim.p1);
    AERIS_EQ(origins.size(), 60u + 12u);
    AERIS_EQ(atlas.pageMutationSerial(0), serial);
    for (s.now = 0; s.now < 600; ++s.now) {
        s.frame();
        AERIS_CHECK(s.reads > 0 && s.reads < 10);
    }
    AERIS_EQ(s.ctx.glyphs.pageEvictions, 0u);
    AERIS_EQ(s.ctx.glyphs.allocationFailures, 0u);
    AERIS_EQ(atlas.pageCount(), 1u);
}
} // namespace

AERIS_MAIN()
