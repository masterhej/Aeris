#include "check.h"
#include "ui/window.h"
#include <algorithm>
#include <chrono>
#include <map>
#include <nuski/core/fs.h>
#include <semaphore>
#include <thread>

namespace {
using namespace aeris;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
namespace nw = nuski::window;
using nuski::gfx::Vec2;

class OrderKeys final : public CredentialStore {
  public:
    std::map<std::string, SecretPtr> values;
    bool delay = false, failWrite = false, failRemove = false;
    std::binary_semaphore entered{0}, proceed{0};

    SecretPtr read(std::string_view id) override {
        return values.at(std::string(id));
    }
    void write(std::string_view id, ByteView key) override {
        if (delay) {
            entered.release();
            proceed.acquire();
        }
        if (failWrite)
            throw Error("Keyring locked.");
        values[std::string(id)] = secret({key.begin(), key.end()});
    }
    void remove(std::string_view id) override {
        if (failRemove)
            throw Error("Keyring cleanup failed.");
        values.erase(std::string(id));
    }
};

class OrderFiles final : public SnapshotFiles {
  public:
    explicit OrderFiles(const fs::path &dir) : disk(dir) {}
    DiskFiles disk;
    std::string failWrite;
    Bytes read(std::string_view name) override {
        return disk.read(name);
    }
    void write(std::string_view name, ByteView data) override {
        if (name == failWrite)
            throw Error("Disk full.");
        disk.write(name, data);
    }
    void remove(std::string_view name) override {
        disk.remove(name);
    }
};

Entries accounts() {
    return {std::make_shared<Entry>("Google", "duplicate", toBytes("synthetic first")),
            std::make_shared<Entry>("GitHub", "hidden", toBytes("synthetic second")),
            std::make_shared<Entry>("Google", "duplicate", toBytes("synthetic third")),
            std::make_shared<Entry>("Other", "hidden", toBytes("synthetic fourth")),
            std::make_shared<Entry>("Google", "last", toBytes("synthetic fifth"), "SHA256", 8, 60)};
}

void compare(const Entry &a, const Entry &b) {
    AERIS_EQ(a.issuer, b.issuer);
    AERIS_EQ(a.account, b.account);
    AERIS_EQ(a.key->bytes(), b.key->bytes());
    AERIS_EQ(a.algorithm, b.algorithm);
    AERIS_EQ(a.digits, b.digits);
    AERIS_EQ(a.period, b.period);
    AERIS_EQ(a.type, b.type);
}

struct Harness {
    fs::path dir = fs::temp_directory_path() / ("aeris-order-" + nuski::core::uuidV4());
    std::shared_ptr<OrderKeys> keys = std::make_shared<OrderKeys>();
    std::shared_ptr<OrderFiles> files = std::make_shared<OrderFiles>(dir);
    std::shared_ptr<VaultStore> store = std::make_shared<VaultStore>(keys, files);
    nuski::HeadlessEventLoop loop;
    int saved = 0, failures = 0;

    ~Harness() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    Window window() {
        return Window([store = store] { return store; }, loop, {}, false, dir / "prefs.ini");
    }
    void wait(Window &w) {
        auto deadline = std::chrono::steady_clock::now() + 5s;
        while (w.isBusy() && std::chrono::steady_clock::now() < deadline) {
            loop.runOnce();
            std::this_thread::sleep_for(1ms);
        }
        AERIS_CHECK(!w.isBusy());
    }
    void open(Window &w, AccountLayout layout = AccountLayout::List) {
        w.root().keep(w.orderSaved.connect([this] { ++saved; }));
        w.root().keep(w.operationFailed.connect([this] { ++failures; }));
        w.resize(920, 850);
        w.show();
        w.load();
        wait(w);
        AERIS_CHECK(w.isReady());
        w.setLayout(layout);
        nuski::gfx::DrawList frame;
        w.renderFrame(frame);
    }
    void verify(Window &w, const Entries &expected) {
        auto disk = store->load();
        AERIS_EQ(disk.entries.size(), expected.size());
        AERIS_EQ(w.model().rowCount(), int(expected.size()));
        for (int i = 0; i < w.model().rowCount(); ++i) {
            compare(*w.model().entry(i), *expected[i]);
            compare(*disk.entries[i], *expected[i]);
        }
        AERIS_EQ(keys->values.size(), 1u);
    }
};

Vec2 point(Window &w, int row, float position = .5f) {
    auto box = w.view().rowRect(row);
    bool cards = w.layout() == AccountLayout::Cards;
    return {box.x + (cards ? position : .5f) * box.width, box.y + (cards ? .5f : position) * box.height};
}

void button(Window &w, Vec2 pt, bool pressed) {
    w.uiContext().dispatch(w.root(), nw::PointerButtonEvent{pt.x, pt.y, nw::MouseButton::Left, pressed});
}

void motion(Window &w, Vec2 pt) {
    w.uiContext().dispatch(w.root(), nw::PointerMoveEvent{pt.x, pt.y});
}

void drag(Window &w, int row, Vec2 to) {
    button(w, point(w, row), true);
    motion(w, to);
    button(w, to, false);
}

void persistence(AccountLayout layout, bool filtered) {
    Harness h;
    auto expected = accounts();
    h.store->replace(expected);
    auto w = h.window();
    h.open(w, layout);
    std::string query = filtered ? "Google" : "";
    w.setSearchText(query);
    const int last = filtered ? 2 : 4;
    AERIS_EQ(w.model().visibleCount(), last + 1);
    w.nativeWindow().setClipboardText("user clipboard");
    drag(w, 0, point(w, last, .9f));
    h.wait(w);
    AERIS_EQ(h.saved, 1);
    std::rotate(expected.begin(), expected.begin() + 1, expected.end());
    h.verify(w, expected);
    AERIS_EQ(w.uiContext().focused(), &w.view());
    AERIS_EQ(w.view().currentRow(), last);
    AERIS_EQ(w.searchText(), query);
    AERIS_CHECK(!w.view().copyFeedbackActive());
    drag(w, last, point(w, 0, .1f));
    h.wait(w);
    AERIS_EQ(h.saved, 2);
    std::rotate(expected.begin() + int(filtered), expected.end() - 1, expected.end());
    h.verify(w, expected);
    AERIS_EQ(w.nativeWindow().clipboardText(), "user clipboard");
    w.close();
    auto reopened = h.window();
    h.open(reopened, layout);
    h.verify(reopened, expected);
}

AERIS_TEST(persistence) {
    for (auto layout : {AccountLayout::List, AccountLayout::Compact, AccountLayout::Cards})
        for (bool filtered : {false, true})
            persistence(layout, filtered);
}

AERIS_TEST(filteredPlacement) {
    Harness h;
    auto expected = accounts();
    expected.pop_back();
    h.store->replace(expected);
    auto w = h.window();
    h.open(w);
    w.setSearchText("Google");
    AERIS_EQ(w.model().visibleCount(), 2);
    drag(w, 0, {100, w.view().bounds.bottom() - 50});
    h.wait(w);
    AERIS_EQ(h.saved, 1);
    std::rotate(expected.begin(), expected.begin() + 1, expected.begin() + 3);
    h.verify(w, expected);
    const auto before = h.files->read("vault.json");
    drag(w, 1, point(w, 1, .9f));
    h.wait(w);
    AERIS_EQ(h.saved, 1);
    AERIS_EQ(h.files->read("vault.json"), before);
}

void saveFailure(std::string failure) {
    Harness h;
    auto expected = accounts();
    h.store->replace(expected);
    auto w = h.window();
    h.open(w);
    const auto before = h.files->read("vault.json");
    const bool committed = failure == "cleanup";
    h.files->failWrite = failure;
    h.keys->failWrite = failure == "keyring";
    h.keys->failRemove = committed;
    drag(w, 0, point(w, 4, .9f));
    h.wait(w);
    AERIS_EQ(h.failures, 1);
    AERIS_EQ(h.saved, int(committed));
    AERIS_CHECK(w.view().states.enabled);
    h.files->failWrite.clear();
    h.keys->failWrite = h.keys->failRemove = false;
    if (!committed) {
        AERIS_EQ(h.files->read("vault.json"), before);
        h.verify(w, expected);
        drag(w, 0, point(w, 4, .9f));
        h.wait(w);
    }
    AERIS_EQ(h.saved, 1);
    std::rotate(expected.begin(), expected.begin() + 1, expected.end());
    h.verify(w, expected);
}

AERIS_TEST(saveFailure) {
    for (auto failure : {"vault.json", "transaction.json", "keyring", "cleanup"})
        saveFailure(failure);
}

void whileSaving(Window &w) {
    AERIS_CHECK(w.view().states.enabled);
    AERIS_CHECK(w.root().find("searchAccounts")->states.enabled);
    auto at = point(w, 0);
    button(w, at, true);
    button(w, at, false);
    AERIS_CHECK(w.view().copyFeedbackActive() && w.clipboard().owns());
    AERIS_CHECK(w.statusText().starts_with("Saving account order"));
    int moves = 0;
    auto connection = w.view().moveRequested.connect([&](int, int) { ++moves; });
    drag(w, 1, point(w, 4, .9f));
    AERIS_EQ(moves, 0);
    w.setSearchText("GitHub");
    AERIS_EQ(w.model().visibleCount(), 1);
    w.close();
    AERIS_CHECK(!w.isClosed());
    AERIS_EQ(w.statusText(), "Finishing save before closing…");
    AERIS_CHECK(w.nativeWindow().clipboardText().empty());
}

AERIS_TEST(pendingSave) {
    Harness h;
    auto expected = accounts();
    h.store->replace(expected);
    auto w = h.window();
    h.open(w);
    h.keys->delay = true;
    {
        struct Unblock {
            OrderKeys &keys;
            ~Unblock() {
                keys.proceed.release();
            }
        } unblock{*h.keys};
        drag(w, 0, point(w, 4, .9f));
        AERIS_CHECK(h.keys->entered.try_acquire_for(5s));
        whileSaving(w);
    }
    h.wait(w);
    AERIS_EQ(h.saved, 1);
    AERIS_CHECK(w.isClosed());
    std::rotate(expected.begin(), expected.begin() + 1, expected.end());
    h.verify(w, expected);
}

AERIS_TEST(autoscroll) {
    Harness h;
    Entries entries;
    for (int i = 0; i < 100; ++i)
        entries.push_back(std::make_shared<Entry>("Account", std::to_string(i), toBytes("synthetic")));
    h.store->replace(entries);
    auto w = h.window();
    h.open(w);
    auto box = w.view().bounds;
    Vec2 bottom{200, box.bottom() - 2};
    button(w, point(w, 0), true);
    motion(w, bottom);
    h.loop.advance(40ms);
    h.loop.runOnce();
    AERIS_CHECK(w.view().offset() > 0);
    motion(w, {200, box.y + 2});
    h.loop.advance(40ms);
    h.loop.runOnce();
    AERIS_EQ(w.view().offset(), 0.f);
    motion(w, bottom);
    nw::KeyEvent escape;
    escape.key = nw::Key::Escape;
    escape.pressed = true;
    w.uiContext().dispatch(w.root(), escape);
    h.loop.advance(100ms);
    h.loop.runOnce();
    button(w, bottom, false);
    AERIS_EQ(w.view().offset(), 0.f);
    AERIS_CHECK(!w.isBusy());
}
} // namespace
AERIS_MAIN()
