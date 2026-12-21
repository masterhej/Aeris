#include "check.h"
#include "storage/prefs.h"
#include "ui/window.h"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <map>
#include <nuski/agent/audits.h>
#include <nuski/core/fs.h>
#include <nuski/core/url.h>
#include <nuski/ui/desktop_controls.h>
#include <nuski/ui/overlays.h>
#include <thread>

using namespace aeris;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
namespace nw = nuski::window;
namespace ui = nuski::ui;

namespace {
struct Keys final : CredentialStore {
    std::map<std::string, SecretPtr> values;
    SecretPtr read(std::string_view id) override {
        return values.at(std::string(id));
    }
    void write(std::string_view id, ByteView key) override {
        values[std::string(id)] = secret({key.begin(), key.end()});
    }
    void remove(std::string_view id) override {
        values.erase(std::string(id));
    }
};

struct Fixture {
    fs::path dir = fs::temp_directory_path() / ("aeris-ui-" + nuski::core::uuidV4());
    fs::path prefs = dir / "appearance.ini";
    std::shared_ptr<Keys> keys = std::make_shared<Keys>();
    std::shared_ptr<DiskFiles> files = std::make_shared<DiskFiles>(dir);
    std::shared_ptr<VaultStore> store = std::make_shared<VaultStore>(keys, files);
    nuski::HeadlessEventLoop loop;

    ~Fixture() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    Window open() {
        return Window([store = store] { return store; }, loop,
                      Window::Native::createHeadless(Window::config(), loop), false, prefs,
                      [] { return 59; });
    }
    void settle(Window &window) {
        auto deadline = std::chrono::steady_clock::now() + 5s;
        while (window.isBusy() && std::chrono::steady_clock::now() < deadline) {
            loop.runOnce();
            std::this_thread::sleep_for(1ms);
        }
        AERIS_CHECK(!window.isBusy());
        frame(window);
    }
    static void frame(Window &window) {
        nuski::gfx::DrawList frame;
        window.renderFrame(frame);
    }
    void load(Window &window) {
        int ready = 0;
        auto connection = window.collectionReady.connect([&] { ++ready; });
        window.show();
        window.load();
        settle(window);
        AERIS_EQ(ready, 1);
        AERIS_CHECK(window.isReady());
    }
};

Entries accounts() {
    Entries result;
    for (std::string issuer : {"Google", "GitHub", "Microsoft", "Proton", "Steam", "Google", "Cloudflare"})
        result.push_back(
            std::make_shared<Entry>(issuer, "user@example.com", toBytes("12345678901234567890")));
    return result;
}

template <class T> T &widget(Window &window, std::string_view id) {
    auto *found = dynamic_cast<T *>(window.root().find(id));
    AERIS_CHECK(found);
    return *found;
}

void key(Window &window, nw::Key key, std::uint8_t mods = 0) {
    nw::KeyEvent event;
    event.key = key;
    event.mods = mods;
    event.pressed = true;
    window.uiContext().dispatch(window.root(), event);
}

void click(Window &window, nuski::gfx::RectF rect) {
    for (bool down : {true, false})
        window.uiContext().dispatch(window.root(), nw::PointerButtonEvent{rect.x + rect.width / 2,
                                                                          rect.y + rect.height / 2,
                                                                          nw::MouseButton::Left, down});
}

void clickButton(Window &window, std::string_view id) {
    click(window, widget<ui::Button>(window, id).bounds);
}

void saveImage(Window &window, const std::string &name) {
    const auto *dir = std::getenv("AERIS_QA_DIR");
    if (!dir || !*dir)
        return;
    fs::create_directories(dir);
    auto png = nuski::gfx::encodePng(window.renderImage());
    AERIS_CHECK(!png.empty());
    AERIS_CHECK(nuski::core::AtomicFile::write(fs::path(dir) / (name + ".png"), asStringView(png)));
}

AERIS_TEST(windowEmpty) {
    Fixture f;
    auto w = f.open();
    f.load(w);
    AERIS_EQ(w.countText(), "0");
    AERIS_CHECK(!w.view().visible);
    AERIS_CHECK(widget<ui::Label>(w, "emptyState").visible);
    key(w, nw::Key::F, nw::ModCtrl);
    AERIS_EQ(w.uiContext().focused(), w.root().find("searchAccounts"));
    saveImage(w, "empty");
}

void presentation(Window &w, std::string theme, std::string layout) {
    w.resize(760, 570);
    AERIS_CHECK(w.triggerAction("theme." + theme));
    AERIS_CHECK(w.triggerAction("layout." + layout));
    AERIS_EQ(w.theme(), theme);
    w.setSearchText("google");
    Fixture::frame(w);
    AERIS_EQ(w.model().visibleCount(), 2);
    AERIS_EQ(w.countText(), "2 of 7");
    if (layout == "Cards") {
        auto first = w.view().rowRect(0), second = w.view().rowRect(1);
        AERIS_EQ(first.y, second.y);
        AERIS_CHECK(first.right() <= second.x);
    }
    w.setSearchText("");
    Fixture::frame(w);
    saveImage(w, theme + "-" + layout);
    w.resize(480, 360);
    Fixture::frame(w);
    auto rect = w.view().bounds;
    AERIS_CHECK(!rect.empty() && rect.right() <= 480 && rect.bottom() <= 360);
    AERIS_CHECK(w.view().rowRect(0).right() <= rect.right());
}

AERIS_TEST(presentation) {
    // Exercise every theme/layout pair without writing preferences for each action.
    nuski::HeadlessEventLoop loop;
    Window w(accounts(), loop, [] { return 59; });
    w.view().setCurrentRow(0);
    for (auto theme : themeNames())
        for (auto layout : {"List", "Compact", "Cards"})
            presentation(w, std::string(theme), layout);
}

AERIS_TEST(copyAnimation) {
    Fixture f;
    f.store->replace(accounts());
    auto w = f.open();
    f.load(w);
    click(w, w.view().rowRect(1));
    AERIS_CHECK(w.view().copyFeedbackActive());
    AERIS_EQ(w.nativeWindow().clipboardText(), "287082");
    saveImage(w, "copied");
    f.loop.advance(1200ms);
    f.loop.runOnce();
    AERIS_CHECK(!w.view().copyFeedbackActive());
    key(w, nw::Key::Return);
    AERIS_CHECK(w.view().copyFeedbackActive());
    AERIS_CHECK(w.clipboard().owns());
    f.loop.advance(1200ms);
    f.loop.runOnce();
    AERIS_CHECK(!w.view().copyFeedbackActive());
}

AERIS_TEST(editMenuCopy) {
    Fixture f;
    f.store->replace(accounts());
    auto w = f.open();
    f.load(w);
    w.uiContext().focus(&w.view());
    w.nativeWindow().setClipboardText("external");
    clickButton(w, "app/menubar/edit");
    Fixture::frame(w);
    AERIS_CHECK(w.uiContext().focused() != &w.view());
    clickButton(w, "app/menubar/edit/popup/edit.copy");
    AERIS_CHECK(!w.root().top());
    AERIS_EQ(w.nativeWindow().clipboardText(), "287082");
    w.clipboard().clear();
    AERIS_CHECK(w.triggerAction("edit.search"));
    AERIS_CHECK(w.triggerAction("edit.copy"));
    AERIS_CHECK(w.nativeWindow().clipboardText().empty());
    AERIS_CHECK(w.triggerAction("help.about"));
    AERIS_CHECK(w.triggerAction("edit.copy"));
    AERIS_CHECK(w.nativeWindow().clipboardText().empty());
}

AERIS_TEST(searchKeyboardFocus) {
    nuski::HeadlessEventLoop loop;
    Window w(accounts(), loop, [] { return 59; });
    Fixture::frame(w);
    w.view().scrollToRow(w.model().visibleCount() - 1);
    auto &search = widget<ui::LineEdit>(w, "searchAccounts");
    click(w, search.bounds);
    AERIS_EQ(w.uiContext().focused(), &search);
    AERIS_CHECK(!w.uiContext().focusVisible());
    key(w, nw::Key::Return);
    AERIS_EQ(w.uiContext().focused(), &w.view());
    AERIS_EQ(w.uiContext().lastFocusReason(), ui::FocusReason::Keyboard);
    AERIS_CHECK(w.uiContext().focusVisible());
    AERIS_EQ(w.view().currentRow(), 0);
    AERIS_EQ(w.view().offset(), 0.f);
}

AERIS_TEST(themeKeyboardFocus) {
    nuski::HeadlessEventLoop loop;
    Window w(accounts(), loop, [] { return 59; });
    w.setTheme("Ocean");
    Fixture::frame(w);
    for (auto id : {"layout.List", "layout.Compact", "layout.Cards", "themeButton"})
        AERIS_EQ(widget<ui::Button>(w, id).focusCornerRadius, 7);
    auto &button = widget<ui::Button>(w, "themeButton");
    w.uiContext().focus(&button, ui::FocusReason::Keyboard);
    key(w, nw::Key::Return);
    Fixture::frame(w);
    AERIS_EQ(w.uiContext().focused(), &widget<ui::PopupMenu>(w, "themeMenu"));
    AERIS_CHECK(widget<ui::Button>(w, "themeMenu/Ocean").states.selected);
    key(w, nw::Key::Down);
    AERIS_CHECK(widget<ui::Button>(w, "themeMenu/Forest").states.selected);
    key(w, nw::Key::Escape);
    AERIS_CHECK(!w.root().top());
    AERIS_EQ(w.theme(), "Ocean");
    AERIS_EQ(w.uiContext().focused(), &button);
    AERIS_EQ(w.uiContext().lastFocusReason(), ui::FocusReason::Restore);
    AERIS_CHECK(w.uiContext().focusVisible());
    key(w, nw::Key::Return);
    Fixture::frame(w);
    key(w, nw::Key::Up);
    key(w, nw::Key::Return);
    AERIS_CHECK(!w.root().top());
    AERIS_EQ(w.theme(), "Midnight");
    AERIS_EQ(w.uiContext().focused(), &button);
}

AERIS_TEST(liveTheme) {
    Fixture f;
    auto w = f.open();
    f.load(w);
    AERIS_EQ(w.theme(), "System");
    nuski::SystemPalette palette{true, {14, 25, 36}, {20, 30, 40}, {255, 255, 255},
                                 {180, 180, 180}, {100, 180, 240}};
    w.nativeWindow().injectPlatformEvent(nw::ThemeChangedEvent{true, palette});
    f.loop.runOnce();
    AERIS_EQ(w.uiContext().theme.window, palette.window);

    clickButton(w, "themeButton");
    Fixture::frame(w);
    AERIS_EQ(w.root().top(), &widget<ui::PopupMenu>(w, "themeMenu"));
    AERIS_CHECK(!widget<ui::Button>(w, "themeMenu/System").states.selected);
    clickButton(w, "themeMenu/Ocean");
    AERIS_CHECK(!w.root().top());
    AERIS_EQ(w.theme(), "Ocean");
    const auto ocean = w.uiContext().theme.window;
    AERIS_CHECK(ocean != palette.window);
    palette.window = {42, 43, 44};
    w.nativeWindow().injectPlatformEvent(nw::ThemeChangedEvent{true, palette});
    f.loop.runOnce();
    AERIS_EQ(w.uiContext().theme.window, ocean);
    w.setTheme("System");
    AERIS_EQ(w.uiContext().theme.window, palette.window);
}

AERIS_TEST(appearancePersistence) {
    Fixture f;
    saveAppearancePrefsToIni(f.prefs, {"Paper", 2});
    {
        auto w = f.open();
        AERIS_EQ(w.theme(), "Paper");
        AERIS_EQ(w.layout(), AccountLayout::Cards);
        w.setTheme("Dark");
        w.setLayout(AccountLayout::Compact);
    }
    auto w = f.open();
    AERIS_EQ(w.theme(), "Dark");
    AERIS_EQ(w.layout(), AccountLayout::Compact);
}

AERIS_TEST(filePicker) {
    Fixture f;
    auto w = f.open();
    f.load(w);
    std::function<void(Window::Paths)> choose;
    w.setFilePickerOverride([&](const nw::FileDialogOptions &options, auto done) {
        AERIS_CHECK(options.multiple);
        AERIS_EQ(options.filters.size(), 2u);
        choose = std::move(done);
    });
    key(w, nw::Key::O, nw::ModCtrl);
    AERIS_CHECK(choose);
    choose({});
    f.loop.runOnce();
    AERIS_CHECK(!w.root().top() && !w.isBusy());
    choose = {};
    click(w, widget<ui::Button>(w, "importButton").bounds);
    AERIS_CHECK(choose);
    AERIS_CHECK(!w.triggerAction("help.about"));
    AERIS_CHECK(!widget<ui::Button>(w, "themeButton").states.enabled);
    clickButton(w, "app/menubar/view");
    AERIS_CHECK(w.root().top());
    choose({FIXTURE_DIR "/unsupported.json"});
    f.loop.runOnce();
    f.settle(w);
    AERIS_EQ(w.root().top(), w.root().find("replacementReview"));
    widget<ui::ModalDialog>(w, "replacementReview").reject();
    AERIS_CHECK(!w.root().top());
    AERIS_CHECK(widget<ui::Button>(w, "themeButton").states.enabled);
}

AERIS_TEST(closeDuringPicker) {
    Fixture f;
    f.store->replace(accounts());
    auto w = f.open();
    f.load(w);
    click(w, w.view().rowRect(0));
    AERIS_CHECK(w.clipboard().owns());
    std::function<void(Window::Paths)> choose;
    w.setFilePickerOverride([&](const auto &, auto done) { choose = std::move(done); });
    AERIS_CHECK(w.triggerAction("file.import"));
    AERIS_CHECK(choose);
    w.close();
    AERIS_CHECK(!w.isClosed());
    AERIS_EQ(w.statusText(), "Close the file picker before closing…");
    AERIS_CHECK(w.nativeWindow().clipboardText().empty());
    choose({FIXTURE_DIR "/unsupported.json"});
    AERIS_CHECK(!w.isClosed());
    f.loop.runOnce();
    AERIS_CHECK(w.isClosed());
    AERIS_CHECK(!w.isBusy() && !w.root().top());
    AERIS_EQ(w.model().rowCount(), 7);
}

AERIS_TEST(closeDuringParse) {
    Fixture f;
    auto w = f.open();
    f.load(w);
    w.dropFiles({FIXTURE_DIR "/unsupported.json"});
    AERIS_CHECK(w.isBusy());
    AERIS_CHECK(!w.triggerAction("help.about"));
    w.close();
    AERIS_CHECK(!w.isClosed());
    f.settle(w);
    AERIS_CHECK(w.isClosed());
    AERIS_CHECK(!w.root().top());
}

void checkDialogFocus(Window &w, std::string_view dialogId, std::string_view targetId) {
    auto &dialog = widget<ui::ModalDialog>(w, dialogId);
    auto &target = widget<ui::Widget>(w, targetId);
    AERIS_EQ(w.root().top(), &dialog);
    AERIS_CHECK(dialog.initialFocus.invoke([&](ui::Widget &initial) { AERIS_EQ(&initial, &target); }));
    AERIS_EQ(w.uiContext().focused(), &target);
    AERIS_EQ(w.uiContext().lastFocusReason(), ui::FocusReason::OverlayOpen);
}

void checkRestored(Window &w, ui::Widget &previous) {
    key(w, nw::Key::Escape);
    AERIS_CHECK(!w.root().top());
    AERIS_EQ(w.uiContext().focused(), &previous);
    AERIS_EQ(w.uiContext().lastFocusReason(), ui::FocusReason::Restore);
    AERIS_CHECK(w.uiContext().focusVisible());
}

AERIS_TEST(dialogFocus) {
    Fixture f;
    f.store->replace(accounts());
    auto w = f.open();
    f.load(w);
    // The theme button stays enabled during asynchronous import parsing.
    auto &previous = widget<ui::Button>(w, "themeButton");
    w.uiContext().focus(&previous, ui::FocusReason::Keyboard);
    w.dropFiles({FIXTURE_DIR "/andotp-current.bin"});
    f.settle(w);
    checkDialogFocus(w, "backupFormatDialog", "backupFormatDialog/current");
    AERIS_CHECK(widget<ui::RadioButton>(w, "backupFormatDialog/current").states.checked);
    checkRestored(w, previous);
    w.dropFiles({FIXTURE_DIR "/aegis-encrypted.json"});
    f.settle(w);
    checkDialogFocus(w, "exportPasswordDialog", "exportPasswordInput");
    checkRestored(w, previous);
    w.dropFiles({FIXTURE_DIR "/unsupported.json"});
    f.settle(w);
    checkDialogFocus(w, "replacementReview", "replacementReview/cancel");
    checkRestored(w, previous);
    AERIS_CHECK(w.triggerAction("file.deleteAll"));
    checkDialogFocus(w, "deleteAllDialog", "deleteAllDialog/cancel");
    checkRestored(w, previous);
    AERIS_EQ(w.model().rowCount(), 7);
}

void checkChildrenFit(const ui::Widget &parent) {
    const auto outer = parent.bounds;
    for (const auto &child : parent.children()) {
        if (!child->visible)
            continue;
        const auto inner = child->bounds;
        AERIS_CHECK(!inner.empty());
        AERIS_CHECK(inner.x >= outer.x && inner.y >= outer.y);
        AERIS_CHECK(inner.right() <= outer.right() + .01f);
        AERIS_CHECK(inner.bottom() <= outer.bottom() + .01f);
        checkChildrenFit(*child);
    }
}

void checkDialogBounds(Window &w, std::string_view id, std::string_view documentId) {
    auto &dialog = widget<ui::ModalDialog>(w, id);
    auto &document = widget<ui::TextEdit>(w, documentId);
    for (auto [width, height] : {std::pair{760u, 570u}, {480u, 360u}}) {
        w.resize(width, height);
        Fixture::frame(w);
        const auto box = dialog.bounds;
        AERIS_CHECK(box.x >= 24 && box.y >= 24);
        AERIS_CHECK(box.right() <= width - 24 && box.bottom() <= height - 24);
        AERIS_CHECK(dialog.preferred.height <= 500);
        AERIS_CHECK(dialog.heading.bounds.bottom() <= dialog.body.bounds.y);
        AERIS_CHECK(dialog.body.bounds.bottom() <= dialog.buttonBar.bounds.y);
        AERIS_CHECK(document.visible && document.bounds.height >= 54);
        checkChildrenFit(dialog);
    }
}

AERIS_TEST(dialogLayout) {
    Fixture f;
    auto w = f.open();
    f.load(w);
    AERIS_CHECK(w.triggerAction("help.about"));
    checkDialogBounds(w, "aboutDialog", "licenseText");
    auto &tabs = widget<ui::TabBar>(w, "aboutTabs");
    AERIS_CHECK(tabs.bounds.bottom() <= widget<ui::TextEdit>(w, "licenseText").bounds.y);
    tabs.select(1);
    checkDialogBounds(w, "aboutDialog", "dependencyText");
    key(w, nw::Key::Escape);
    w.dropFiles({FIXTURE_DIR "/unsupported.json"});
    f.settle(w);
    checkDialogBounds(w, "replacementReview", "replacementExclusions");
}

void review(Fixture &f, Window &w, bool accept) {
    auto url = nuski::core::Url::fromLocalPath(fs::absolute(FIXTURE_DIR "/unsupported.json"));
    AERIS_CHECK(url);
    w.nativeWindow().injectPlatformEvent(nw::FileDropEvent{0, 0, {url->toString()}});
    f.loop.runOnce();
    f.settle(w);
    auto &dialog = widget<ui::ModalDialog>(w, "replacementReview");
    AERIS_EQ(w.root().top(), &dialog);
    auto &excluded = widget<ui::TextEdit>(w, "replacementExclusions");
    AERIS_CHECK(excluded.readOnly && excluded.wordWrap);
    AERIS_CHECK(excluded.text().find("HOTP") != std::string::npos);
    AERIS_CHECK(excluded.text().find("Counter account") != std::string::npos);
    if (accept)
        click(w, widget<ui::Button>(w, "confirmReplacement").bounds);
    else
        key(w, nw::Key::Escape);
    f.settle(w);
    AERIS_CHECK(!w.root().top());
}

void copyAndOverwrite(Window &w) {
    w.uiContext().focus(&w.view());
    key(w, nw::Key::Return);
    AERIS_EQ(w.nativeWindow().clipboardText(), "287082");
    w.nativeWindow().setClipboardText("external");
    w.clipboard().clear();
    AERIS_EQ(w.nativeWindow().clipboardText(), "external");
    key(w, nw::Key::C, nw::ModCtrl);
    AERIS_EQ(w.nativeWindow().clipboardText(), "287082");
}

AERIS_TEST(workflow) {
    Fixture f;
    f.store->replace(accounts());
    auto before = f.files->read("vault.json");
    auto w = f.open();
    f.load(w);
    copyAndOverwrite(w);
    int failures = 0;
    auto connection = w.operationFailed.connect([&] { ++failures; });
    w.dropFiles({"https://example.test/export"});
    AERIS_EQ(w.statusText(), "Drop local export files only.");
    w.dropFiles({FIXTURE_DIR "/corrupt-secret.json"});
    f.settle(w);
    AERIS_EQ(failures, 2);
    AERIS_EQ(f.files->read("vault.json"), before);
    review(f, w, false);
    AERIS_EQ(w.statusText(), "Import cancelled. Existing accounts kept.");
    AERIS_EQ(f.files->read("vault.json"), before);
    AERIS_EQ(w.model().rowCount(), 7);
    review(f, w, true);
    auto loaded = f.store->load();
    AERIS_EQ(loaded.entries.size(), 1u);
    AERIS_EQ(loaded.entries.front()->issuer, "Étoile 日本");
    AERIS_EQ(w.model().entry(0)->issuer, "Étoile 日本");
    AERIS_CHECK(w.nativeWindow().clipboardText().empty());
    click(w, w.view().rowRect(0));
    AERIS_CHECK(w.clipboard().owns());
    AERIS_CHECK(w.triggerAction("file.deleteAll"));
    widget<ui::ModalDialog>(w, "deleteAllDialog").accept();
    f.settle(w);
    AERIS_CHECK(f.store->load().entries.empty());
    AERIS_CHECK(f.keys->values.empty());
    AERIS_CHECK(w.nativeWindow().clipboardText().empty());
    AERIS_EQ(w.model().rowCount(), 0);
}

AERIS_TEST(retryAndCancelDelete) {
    Fixture f;
    f.store->replace(accounts());
    auto w = f.open();
    f.load(w);
    auto &retry = widget<ui::Button>(w, "retryButton");
    int failures = 0;
    auto connection = w.operationFailed.connect([&] { ++failures; });
    w.dropFiles({FIXTURE_DIR "/corrupt-secret.json"});
    f.settle(w);
    AERIS_CHECK(retry.visible);
    click(w, retry.bounds);
    AERIS_CHECK(w.isBusy() && !retry.visible);
    f.settle(w);
    AERIS_EQ(failures, 2);
    AERIS_CHECK(retry.visible);
    AERIS_CHECK(w.triggerAction("file.deleteAll"));
    widget<ui::ModalDialog>(w, "deleteAllDialog").reject();
    AERIS_CHECK(!w.root().top() && !w.isBusy());
    AERIS_CHECK(!retry.visible);
    AERIS_EQ(w.model().rowCount(), 7);
    AERIS_EQ(f.store->load().entries.size(), 7u);
}

AERIS_TEST(appearanceErrorClearsRetry) {
    Fixture f;
    auto w = f.open();
    f.load(w);
    auto &retry = widget<ui::Button>(w, "retryButton");
    w.dropFiles({FIXTURE_DIR "/corrupt-secret.json"});
    f.settle(w);
    AERIS_CHECK(retry.visible);
    // A directory at the INI path also prevents writes when running as root.
    fs::create_directories(f.prefs);
    w.setTheme("Dark");
    AERIS_CHECK(w.statusText().find("appearance preferences") != std::string::npos);
    AERIS_CHECK(!retry.visible);
    Fixture::frame(w);
    AERIS_CHECK(!retry.visible);
}

AERIS_TEST(legacyExport) {
    Fixture f;
    auto w = f.open();
    f.load(w);
    w.dropFiles({FIXTURE_DIR "/andotp-legacy.bin"});
    f.settle(w);
    clickButton(w, "backupFormatDialog/cancel");
    AERIS_CHECK(!w.root().top() && !w.isBusy());
    AERIS_EQ(w.statusText(), "Import cancelled. Existing accounts kept.");
    AERIS_CHECK(!widget<ui::Button>(w, "retryButton").visible);

    w.dropFiles({FIXTURE_DIR "/andotp-legacy.bin"});
    f.settle(w);
    auto &legacy = widget<ui::RadioButton>(w, "backupFormatDialog/legacy");
    AERIS_EQ(legacy.accessibleName, "andOTP legacy (SHA-256)");
    AERIS_CHECK(!legacy.states.checked);
    click(w, legacy.bounds);
    AERIS_CHECK(legacy.states.checked);
    clickButton(w, "backupFormatDialog/ok");
    f.settle(w);
    widget<ui::LineEdit>(w, "exportPasswordInput").setText("synthetic päss🔐");
    key(w, nw::Key::Return);
    f.settle(w);
    widget<ui::ModalDialog>(w, "replacementReview").reject();
    AERIS_CHECK(!w.root().top());
    AERIS_CHECK(!widget<ui::Button>(w, "retryButton").visible);
}

AERIS_TEST(encryptedExport) {
    Fixture f;
    auto w = f.open();
    f.load(w);
    w.dropFiles({FIXTURE_DIR "/andotp-current.bin"});
    f.settle(w);
    widget<ui::ModalDialog>(w, "backupFormatDialog").accept();
    f.settle(w);
    auto &input = widget<ui::LineEdit>(w, "exportPasswordInput");
    AERIS_CHECK(input.passwordMode && input.sensitiveData);
    AERIS_EQ(w.uiContext().focused(), &input);
    input.setText("synthetic päss🔐");
    key(w, nw::Key::Return);
    AERIS_CHECK(input.text().empty());
    f.settle(w);
    widget<ui::ModalDialog>(w, "replacementReview").reject();
    f.settle(w);
    w.dropFiles({FIXTURE_DIR "/aegis-encrypted.json"});
    f.settle(w);
    auto &cancel = widget<ui::LineEdit>(w, "exportPasswordInput");
    cancel.setText("discard this longer password");
    cancel.select(7, cancel.text().size());
    key(w, nw::Key::Backspace);
    AERIS_EQ(cancel.text(), "discard");
    key(w, nw::Key::Escape);
    AERIS_CHECK(cancel.text().empty());
    AERIS_CHECK(!w.root().top());
    AERIS_CHECK(f.keys->values.empty());
}

AERIS_TEST(closeWipesPasswordDialog) {
    Fixture f;
    auto w = f.open();
    f.load(w);
    w.dropFiles({FIXTURE_DIR "/aegis-encrypted.json"});
    f.settle(w);
    auto &input = widget<ui::LineEdit>(w, "exportPasswordInput");
    bool cleared = false;
    input.keep(input.changed.connect([&](const std::string &text) {
        if (text.empty())
            cleared = true;
    }));
    input.setText("closing-secret");
    AERIS_EQ(input.text(), "closing-secret");
    w.close();
    f.settle(w);
    AERIS_CHECK(w.isClosed());
    AERIS_CHECK(!w.root().top());
    AERIS_CHECK(cleared);
}

AERIS_TEST(about) {
    Fixture f;
    auto w = f.open();
    f.load(w);
    AERIS_CHECK(w.triggerAction("help.about"));
    Fixture::frame(w);
    auto &dialog = widget<ui::ModalDialog>(w, "aboutDialog");
    AERIS_CHECK(w.triggerAction("help.about"));
    AERIS_EQ(w.root().top(), &dialog);
    auto &license = widget<ui::TextEdit>(w, "licenseText");
    AERIS_CHECK(license.text().find("GPL-3.0-only") != std::string::npos);
    AERIS_CHECK(license.text().find("WITHOUT ANY WARRANTY") != std::string::npos);
    saveImage(w, "about-license");
    widget<ui::TabBar>(w, "aboutTabs").select(1);
    Fixture::frame(w);
    auto &deps = widget<ui::TextEdit>(w, "dependencyText");
    AERIS_CHECK(deps.visible && !license.visible);
    AERIS_CHECK(deps.text().find("Nuski") != std::string::npos);
    AERIS_CHECK(deps.text().find("THIRD_PARTY_NOTICES.md") != std::string::npos);
    AERIS_CHECK(deps.text().find("## ") == std::string::npos);
    saveImage(w, "about");
    dialog.reject();
    AERIS_CHECK(!w.root().top());
}

AERIS_TEST(headlessAudit) {
    nuski::HeadlessEventLoop loop;
    Window w(accounts(), loop, [] { return 59; });
    w.view().setCurrentRow(0);
    for (auto [name, layout] : {std::pair{"Light", AccountLayout::Compact},
                                {"Dark", AccountLayout::Cards},
                                {"Midnight", AccountLayout::List}}) {
        w.setTheme(name);
        w.setLayout(layout);
        nuski::gfx::DrawList frame;
        w.renderFrame(frame);
        auto report = nuski::agent::runAudits(w.root(), w.uiContext(), frame);
        if (!report.passed)
            AERIS_FAIL(report.toJson().serialize());
    }
}
} // namespace

int main(int argc, char **argv) {
    // Preserve completed case names in CTest output even if the suite times out.
    std::cout << std::unitbuf;
    return aeris::test::runAll(argc, argv);
}
