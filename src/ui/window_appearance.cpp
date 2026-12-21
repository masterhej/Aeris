#include "window.h"
#include "icons.h"
#include "storage/prefs.h"
#include <algorithm>
#include <nuski/ui/overlays.h>

namespace aeris {
using namespace nuski::ui;
namespace {
struct LayoutChoice {
    AccountLayout layout;
    const char *name;
    Glyph glyph;
    Key key;
    const char *shortcut;
};
constexpr LayoutChoice layouts[] = {
    {AccountLayout::List, "List", Glyph::List, Key::Digit1, "Ctrl+1"},
    {AccountLayout::Compact, "Compact", Glyph::Compact, Key::Digit2, "Ctrl+2"},
    {AccountLayout::Cards, "Cards", Glyph::Cards, Key::Digit3, "Ctrl+3"}};

class GlyphButton final : public Button {
    Glyph glyph_;

  public:
    GlyphButton(Glyph glyph, std::string name) : Button(std::move(name)), glyph_(glyph) {
        tooltip = accessibleName;
        focusCornerRadius = 7;
        flexShrink = 0;
    }
    SizeF measure(float, float) override {
        return {glyph_ == Glyph::Palette ? 46 + textWidth("Theme") : 36.f, 34};
    }
    void paint(Painter &p, UiContext &ctx) override {
        paintBackground(p, ctx, focusCornerRadius);
        auto ink = foreground(ctx);
        paintGlyph(p, ctx, {bounds.x + 9, bounds.y + (bounds.height - 18) / 2, 18, 18}, glyph_, ink);
        if (glyph_ == Glyph::Palette)
            ctx.text(p, {bounds.x + 34, bounds.y, bounds.width - 38, bounds.height}, "Theme", ink);
    }
};
} // namespace

void Window::setupHeader(FlexBox &column) {
    auto &header = column.emplace<FlexBox>(Direction::Row, 10);
    header.align = Align::Center;
    header.flexShrink = 0;
    header.emplace<Label>("Accounts", 21.f).semanticId = "app/title";
    count_ = &header.emplace<Label>("0");
    count_->semanticId = "accountCount";
    header.emplace<Widget>().flexGrow = 1;
    import_ = &header.emplace<Button>("Import…", ButtonVariant::Primary);
    import_->semanticId = "importButton";
    import_->keep(import_->clicked.connect([this] { pick(); }));

    auto &toolbar = column.emplace<FlexBox>(Direction::Row, 6);
    toolbar.flexShrink = 0;
    search_ = &toolbar.emplace<LineEdit>();
    search_->semanticId = "searchAccounts";
    search_->placeholder = search_->accessibleName = "Search accounts";
    search_->flexGrow = 1;
    search_->clearable = true;
    search_->keep(search_->changed.connect([this](const std::string &query) {
        model_.setFilter(query);
        list_->scrollTo(0);
        refresh();
    }));
    search_->keep(search_->escapePressed.connect([this] { setSearchText(""); }));
    search_->keep(search_->enterPressed.connect([this] {
        if (model_.visibleCount()) {
            list_->setCurrentRow(0);
            list_->scrollToRow(0);
            ctx_.focus(list_, FocusReason::Keyboard);
        }
    }));
    static_assert(std::size(layouts) == std::tuple_size_v<decltype(layoutButtons_)>);
    for (auto choice : layouts) {
        auto &button = toolbar.emplace<GlyphButton>(choice.glyph, std::string(choice.name) + " layout");
        layoutButtons_[static_cast<std::size_t>(choice.layout)] = &button;
        button.semanticId = std::string("layout.") + choice.name;
        button.keep(button.clicked.connect([this, choice] { setLayout(choice.layout); }));
    }
    themeButton_ = &toolbar.emplace<GlyphButton>(Glyph::Palette, "Choose theme");
    themeButton_->semanticId = "themeButton";
    themeButton_->keep(themeButton_->clicked.connect([this] { themeMenu(); }));
}

void Window::setupMenus(MenuBar &bar) {
    auto add = [this](std::string id, std::string label, std::function<void()> fn, Key key = Key::Unknown,
                      std::string shortcut = {}, bool check = false) {
        Action action;
        action.id = std::move(id);
        action.label = std::move(label);
        action.key = key;
        action.mods = key == Key::Unknown ? nuski::window::ModNone : nuski::window::ModCtrl;
        action.shortcutHint = std::move(shortcut);
        action.checkable = check;
        action.trigger = std::move(fn);
        actions_.registerAction(std::move(action));
    };
    add("file.import", "Import / Replace…", [this] { pick(); }, Key::O, "Ctrl+O");
    add("file.deleteAll", "Delete all…", [this] { deleteAll(); });
    add("file.quit", "Quit", [this] { close(); }, Key::Q, "Ctrl+Q");
    bar.addMenu("file", "File", {"file.import", "file.deleteAll", "", "file.quit"});
    add(
        "edit.copy", "Copy code",
        [this] {
            if (ctx_.focused() != search_ && !root_.top())
                copyCurrent();
        },
        Key::C, "Ctrl+C");
    add("edit.search", "Search", [this] { ctx_.focus(search_); }, Key::F, "Ctrl+F");
    bar.addMenu("edit", "Edit", {"edit.copy", "edit.search"});
    std::vector<std::string> view;
    for (auto choice : layouts) {
        view.emplace_back(std::string("layout.") + choice.name);
        add(
            view.back(), choice.name, [this, choice] { setLayout(choice.layout); }, choice.key,
            choice.shortcut, true);
    }
    view.emplace_back();
    for (auto name : themeNames()) {
        view.emplace_back("theme." + std::string(name));
        add(view.back(), std::string(name), [this, name] { setTheme(name); }, Key::Unknown, {}, true);
    }
    bar.addMenu("view", "View", std::move(view));
    add("help.about", "About Aeris", [this] { about(); });
    bar.addMenu("help", "Help", {"help.about"});
    actions_.bindShortcuts(ctx_);
}

void Window::themeMenu() {
    if (picking_ || root_.top())
        return;
    auto menu = std::make_unique<PopupMenu>();
    menu->semanticId = "themeMenu";
    const auto names = themeNames();
    for (std::size_t i = 0; i < names.size(); ++i) {
        const bool active = names[i] == theme_;
        menu->addItem(std::string(names[i]), std::string(names[i]), true, active);
        if (active && ctx_.focusVisible())
            menu->highlight(i);
    }
    menu->keep(menu->triggered.connect([this](const std::string &name) { setTheme(name); }));
    root_.push(std::move(menu), ctx_, themeButton_->bounds);
    window_->requestFrame();
}

void Window::loadAppearance() {
    AppearancePrefs prefs;
    if (factory_)
        prefs = prefsPath_.empty() ? loadAppearancePrefs() : loadAppearancePrefsFromIni(prefsPath_);
    const auto names = themeNames();
    if (std::find(names.begin(), names.end(), prefs.theme) != names.end())
        theme_ = prefs.theme;
    applyTheme();
    updateLayout(static_cast<AccountLayout>(prefs.layout));
}

void Window::saveAppearance() {
    if (!factory_)
        return;
    AppearancePrefs prefs{theme_, static_cast<int>(layout())};
    try {
        if (prefsPath_.empty())
            saveAppearancePrefs(prefs);
        else
            saveAppearancePrefsToIni(prefsPath_, prefs);
    } catch (const Error &e) {
        showError(e.message());
    }
}

void Window::applyTheme() {
    ctx_.theme = toNuskiThemeTokens(themePalette(theme_, systemPalette_));
    for (auto name : themeNames())
        actions_.setChecked("theme." + std::string(name), name == theme_);
    window_->requestFrame();
}

void Window::setTheme(std::string_view name) {
    const auto names = themeNames();
    if (std::find(names.begin(), names.end(), name) == names.end())
        return;
    theme_ = name;
    applyTheme();
    saveAppearance();
}

void Window::updateLayout(AccountLayout value) {
    list_->setAccountLayout(value);
    for (auto choice : layouts) {
        auto &button = *layoutButtons_[static_cast<std::size_t>(choice.layout)];
        const bool active = value == choice.layout;
        actions_.setChecked(button.semanticId, active);
        button.states.checked = active;
        button.variant = active ? ButtonVariant::Primary : ButtonVariant::Tonal;
    }
    window_->requestFrame();
}

void Window::setLayout(AccountLayout value) {
    updateLayout(value);
    saveAppearance();
}
} // namespace aeris
