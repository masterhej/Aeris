#include "check.h"
#include "core/error.h"
#include "import/importer.h"
#include "storage/prefs.h"
#include "storage/vault.h"
#include <chrono>
#include <fstream>
#include <future>
#include <map>
#include <nuski/core/json.h>
#include <thread>

#ifdef __linux__
#include <cstdlib>
#include <cstring>
#include <nuski/core/dbus_wire.h>
#include <optional>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace aeris::detail {
SecretPtr runKeyringTask(std::function<SecretPtr()> task, std::chrono::milliseconds timeout);
}

using namespace aeris;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using Json = nuski::core::JsonValue;

class MemoryCredentials final : public CredentialStore {
  public:
    std::map<std::string, SecretPtr, std::less<>> values;
    bool unavailable = false, failRemove = false;
    SecretPtr read(std::string_view id) override {
        auto it = values.find(id);
        if (unavailable || it == values.end())
            throw Error("Keyring unavailable.");
        return it->second;
    }
    void write(std::string_view id, ByteView key) override {
        if (unavailable)
            throw Error("Keyring unavailable.");
        values[std::string(id)] = secret(Bytes(key.begin(), key.end()));
    }
    void remove(std::string_view id) override {
        if (unavailable || failRemove)
            throw Error("Cleanup failed.");
        values.erase(std::string(id));
    }
};

class MemoryFiles final : public SnapshotFiles {
  public:
    std::map<std::string, Bytes, std::less<>> values;
    std::string failWrite, failRemove, failSync;
    Bytes read(std::string_view name) override {
        auto it = values.find(name);
        return it == values.end() ? Bytes{} : it->second;
    }
    void write(std::string_view name, ByteView data) override {
        if (name == failWrite)
            throw Error("Disk full.");
        values[std::string(name)] = Bytes(data.begin(), data.end());
        if (name == failSync)
            throw Error("Directory sync failed.");
    }
    void remove(std::string_view name) override {
        if (name == failRemove)
            throw Error("Removal failed.");
        values.erase(std::string(name));
    }
};

struct Harness {
    std::shared_ptr<MemoryCredentials> keys = std::make_shared<MemoryCredentials>();
    std::shared_ptr<MemoryFiles> files = std::make_shared<MemoryFiles>();
    VaultStore store{keys, files};
    Entries a{std::make_shared<Entry>("issuer A", "account A", toBytes("secret A"))};
    Entries b{std::make_shared<Entry>("issuer B", "account B", toBytes("secret B"))};
};

static std::string issuer(VaultStore &store) {
    return store.load().entries.at(0)->issuer;
}

AERIS_TEST(roundtrip) {
    Harness h;
    AERIS_CHECK(h.store.load().entries.empty());
    h.store.replace(h.a);
    auto original = h.keys->values.begin()->first;
    AERIS_EQ(issuer(h.store), std::string("issuer A"));
    h.store.replace(h.b);
    AERIS_EQ(h.keys->values.size(), 1u);
    AERIS_CHECK(h.keys->values.begin()->first != original);
    AERIS_EQ(issuer(h.store), std::string("issuer B"));
    h.store.clear();
    AERIS_CHECK(h.store.load().entries.empty());
    AERIS_CHECK(h.keys->values.empty());
    AERIS_CHECK(h.files->values.empty());
}

AERIS_TEST(writeRollback) {
    Harness h;
    h.store.replace(h.a);
    auto old = h.files->values["vault.json"];
    h.files->failWrite = "vault.json";
    AERIS_THROWS(h.store.replace(h.b), Error);
    AERIS_EQ(h.files->values["vault.json"], old);
    AERIS_EQ(h.keys->values.size(), 1u);
    AERIS_EQ(issuer(h.store), std::string("issuer A"));
}

AERIS_TEST(keyringRollback) {
    Harness h;
    h.store.replace(h.a);
    auto old = h.files->values["vault.json"];
    h.keys->unavailable = true;
    AERIS_THROWS(h.store.replace(h.b), Error);
    AERIS_EQ(h.files->values["vault.json"], old);
    AERIS_THROWS(h.store.load(), Error);
    h.keys->unavailable = false;
    AERIS_EQ(issuer(h.store), std::string("issuer A"));
    AERIS_EQ(h.keys->values.size(), 1u);
}

AERIS_TEST(journalFailure) {
    Harness h;
    h.store.replace(h.a);
    h.files->failWrite = "transaction.json";
    AERIS_THROWS(h.store.replace(h.b), Error);
    AERIS_EQ(h.keys->values.size(), 1u);
    AERIS_EQ(issuer(h.store), std::string("issuer A"));
}

AERIS_TEST(cleanupRecovery) {
    Harness h;
    h.store.replace(h.a);
    h.keys->failRemove = true;
    auto r = h.store.replace(h.b);
    AERIS_CHECK(!r.warning.empty());
    AERIS_EQ(h.keys->values.size(), 2u);
    AERIS_CHECK(h.files->values.contains("transaction.json"));
    h.keys->failRemove = false;
    VaultStore reopened(h.keys, h.files);
    AERIS_EQ(issuer(reopened), std::string("issuer B"));
    AERIS_EQ(h.keys->values.size(), 1u);
    AERIS_CHECK(!h.files->values.contains("transaction.json"));
}
static Bytes journalFor(const std::vector<std::string> &ids, bool deleting) {
    Json journal =
        Json::Object{{"version", 1}, {"keys", Json::Array(ids.begin(), ids.end())}, {"deleting", deleting}};
    return toBytes(journal.serialize());
}

AERIS_TEST(interruptedStage) {
    Harness h;
    h.store.replace(h.a);
    auto old = h.keys->values.begin()->first;
    std::string staged = "00000000-0000-4000-8000-000000000001";
    h.files->values["transaction.json"] = journalFor({old, staged}, false);
    h.keys->values[staged] = secret(crypto::random(32));
    VaultStore reopened(h.keys, h.files);
    AERIS_EQ(issuer(reopened), std::string("issuer A"));
    AERIS_EQ(h.keys->values.size(), 1u);
    AERIS_CHECK(h.keys->values.contains(old));
}

AERIS_TEST(interruptedDelete) {
    Harness h;
    h.store.replace(h.a);
    h.files->values["transaction.json"] = journalFor({h.keys->values.begin()->first}, true);
    VaultStore reopened(h.keys, h.files);
    AERIS_CHECK(reopened.load().entries.empty());
    AERIS_CHECK(h.keys->values.empty());
    AERIS_CHECK(h.files->values.empty());
}

AERIS_TEST(deletionFailure) {
    Harness h;
    h.store.replace(h.a);
    h.keys->failRemove = true;
    AERIS_THROWS(h.store.clear(), Error);
    AERIS_CHECK(!h.files->values.contains("vault.json"));
    AERIS_CHECK(h.files->values.contains("transaction.json"));
    h.keys->failRemove = false;
    AERIS_CHECK(h.store.load().entries.empty());
    AERIS_CHECK(h.keys->values.empty());
    AERIS_CHECK(h.files->values.empty());
}

AERIS_TEST(deleteDuringPendingCleanup) {
    Harness h;
    h.store.replace(h.a);
    h.keys->failRemove = true;
    AERIS_CHECK(!h.store.replace(h.b).warning.empty());
    AERIS_THROWS(h.store.clear(), Error);
    AERIS_CHECK(!h.files->values.contains("vault.json"));
    h.keys->failRemove = false;
    AERIS_CHECK(h.store.load().entries.empty());
    AERIS_CHECK(h.keys->values.empty());
    AERIS_CHECK(h.files->values.empty());
}

struct TempDir {
    fs::path path = fs::temp_directory_path() / ("aeris-" + crypto::toHex(crypto::random(16)));
    TempDir() {
        AERIS_CHECK(fs::create_directory(path));
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

static std::string contents(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    AERIS_CHECK(in.good());
    return {std::istreambuf_iterator<char>(in), {}};
}

AERIS_TEST(staleStaging) {
    TempDir dir;
    const auto stale = {"vault.json.Abc123", ".transaction.json.23ABef", ".nuski-test"};
    const auto keep = {"other.txt", "vault.json.Abc12", "transaction.json.a_b123", "vault.json.ABCDEFG"};
    for (auto name : stale)
        std::ofstream(dir.path / name) << "encrypted staging";
    for (auto name : keep)
        std::ofstream(dir.path / name) << "keep";
    DiskFiles files(dir.path);
    for (auto name : stale)
        AERIS_CHECK(!fs::exists(dir.path / name));
    for (auto name : keep)
        AERIS_EQ(contents(dir.path / name), "keep");
}

#ifndef _WIN32
AERIS_TEST(symlinkedDataDirectory) {
    TempDir dir;
    const auto data = dir.path / "data";
    const auto link = dir.path / "link";
    const auto target = dir.path / "unrelated";
    fs::create_directory(data);
    fs::create_directory_symlink(data, link);
    std::ofstream(target) << "keep";
    fs::create_symlink(target, data / ".vault.json.Abc123");
    fs::create_symlink(dir.path / "missing", data / ".nuski-dangling");

    DiskFiles files(link);
    AERIS_CHECK(fs::is_empty(data));
    AERIS_EQ(contents(target), "keep");
    files.write("vault.json", asBytes("snapshot"));
    AERIS_EQ(contents(data / "vault.json"), "snapshot");
    fs::create_symlink(target, data / "transaction.json");
    AERIS_THROWS(files.read("transaction.json"), Error);
    AERIS_THROWS(files.write("transaction.json", asBytes("journal")), Error);
    AERIS_EQ(contents(target), "keep");
}

AERIS_TEST(readPreservesPermissions) {
    TempDir dir;
    DiskFiles files(dir.path);
    const auto path = dir.path / "vault.json";
    files.write("vault.json", asBytes("snapshot"));
    fs::permissions(path, fs::perms::owner_read);
    AERIS_EQ(files.read("vault.json"), toBytes("snapshot"));
    AERIS_EQ(fs::status(path).permissions(), fs::perms::owner_read);
}
#endif

AERIS_TEST(diskIsEncrypted) {
    TempDir dir;
    auto files = std::make_shared<DiskFiles>(dir.path);
    auto keys = std::make_shared<MemoryCredentials>();
    VaultStore store(keys, files);
    Entries entries{std::make_shared<Entry>("PRIVATE ISSUER", "PRIVATE ACCOUNT", toBytes("NEVER_PLAINTEXT"))};
    store.replace(entries);
    AERIS_EQ(issuer(store), "PRIVATE ISSUER");
    for (const auto &entry : fs::directory_iterator(dir.path)) {
        auto bytes = contents(entry.path());
        AERIS_EQ(bytes.find("NEVER_PLAINTEXT"), bytes.npos);
        AERIS_EQ(bytes.find("PRIVATE"), bytes.npos);
        AERIS_EQ(bytes.find(crypto::toBase64(asBytes("NEVER_PLAINTEXT"))), bytes.npos);
    }
#ifndef _WIN32
    AERIS_EQ(fs::status(dir.path).permissions(), fs::perms::owner_all);
    AERIS_EQ(fs::status(dir.path / "vault.json").permissions(),
             fs::perms::owner_read | fs::perms::owner_write);
#endif
    store.clear();
    AERIS_CHECK(fs::is_empty(dir.path));
}

AERIS_TEST(diskReadCap) {
    TempDir dir;
    DiskFiles files(dir.path);
    files.write("vault.json", asBytes("test"));
    fs::resize_file(dir.path / "vault.json", 32 * 1024 * 1024 + 1);
    AERIS_THROWS(files.read("vault.json"), Error);
}

AERIS_TEST(corruptSnapshot) {
    Harness h;
    h.store.replace(h.a);
    auto &bytes = h.files->values["vault.json"];
    auto doc = Json::parse(asStringView(bytes));
    AERIS_CHECK(doc && doc->getIf<Json::Object>());
    auto &cipher = *doc->getIf<Json::Object>()->at("cipher").getIf<std::string>();
    cipher.at(0) = cipher.at(0) == 'A' ? 'B' : 'A';
    bytes = toBytes(doc->serialize());
    AERIS_THROWS(h.store.load(), Error);
    AERIS_EQ(h.keys->values.size(), 1u);
}

AERIS_TEST(unsupportedVaultVersion) {
    Harness h;
    h.files->values["vault.json"] = toBytes(R"({"version":2})");
    try {
        h.store.load();
        AERIS_FAIL("Expected an unsupported encrypted vault version error.");
    } catch (const Error &e) {
        AERIS_EQ(e.message(), "Unsupported encrypted vault version.");
    }
}

AERIS_TEST(parseFailurePreserves) {
    Harness h;
    h.store.replace(h.a);
    auto before = h.files->values;
    const ImportFile bad{toBytes("[]"), false};
    AERIS_THROWS(Importer::parse(std::span<const ImportFile>(&bad, 1)), Error);
    AERIS_THROWS(h.store.replace({}), Error);
    AERIS_EQ(h.files->values, before);
    h.files->values["vault.json"] = toBytes("{invalid JSON");
    before = h.files->values;
    AERIS_THROWS(h.store.replace(h.b), Error);
    AERIS_THROWS(h.store.load(), Error);
    AERIS_EQ(h.files->values, before);
    AERIS_EQ(h.keys->values.size(), 1u);
}

AERIS_TEST(syncAfterCommit) {
    Harness h;
    h.store.replace(h.a);
    h.files->failSync = "vault.json";
    AERIS_CHECK(!h.store.replace(h.b).warning.empty());
    AERIS_EQ(issuer(h.store), "issuer B");
    AERIS_EQ(h.keys->values.size(), 1u);
}

AERIS_TEST(vaultFormat) {
    Harness h;
    h.store.replace(h.a);
    auto &id = h.keys->values.begin()->first;
    AERIS_EQ(id.size(), 36u);
    AERIS_EQ(id.at(14), '4');
    AERIS_CHECK(std::string_view("89ab").find(id.at(19)) != std::string_view::npos);
    auto doc = Json::parse(asStringView(h.files->values.at("vault.json")));
    AERIS_CHECK(doc && doc->getIf<Json::Object>());
    auto &obj = *doc->getIf<Json::Object>();
    AERIS_EQ(obj.size(), 4u);
    AERIS_EQ(obj.at("key"), Json(id));
    AERIS_EQ(obj.at("version"), Json(1));
    auto nonce = crypto::base64(*obj.at("nonce").getIf<std::string>());
    auto cipher = crypto::base64(*obj.at("cipher").getIf<std::string>());
    auto bytes = crypto::open(cipher, h.keys->read(id)->view(), nonce, asBytes("Aeris/v1/" + id));
    auto plain = Json::parse(asStringView(bytes));
    auto expected = Json::parse(
        R"({"version":1,"entries":[{"issuer":"issuer A","account":"account A","secret":"c2VjcmV0IEE=","algorithm":"SHA1","digits":6,"period":30,"steam":false}]})");
    AERIS_CHECK(expected && plain == expected);
}

AERIS_TEST(invalidTransactionIds) {
    Harness h;
    h.store.replace(h.a);
    for (auto id : {"00000000-0000-0000-0000-000000000000", "00000000-0000-4000-8000-00000000000z",
                    "{00000000-0000-4000-8000-000000000001}", "00000000000040008000000000000001"}) {
        h.files->values["transaction.json"] = journalFor({id}, true);
        AERIS_THROWS(h.store.load(), Error);
        AERIS_CHECK(h.files->values.contains("vault.json"));
    }
}

AERIS_TEST(appearanceRoundTrip) {
    TempDir dir;
    auto path = dir.path / "nested" / "aeris.conf";
    auto defaults = loadAppearancePrefsFromIni(path);
    AERIS_EQ(defaults.theme, "System");
    AERIS_EQ(defaults.layout, 0);
    saveAppearancePrefsToIni(path, {"Ocean", 2});
    auto saved = loadAppearancePrefsFromIni(path);
    AERIS_EQ(saved.theme, "Ocean");
    AERIS_EQ(saved.layout, 2);
    saveAppearancePrefsToIni(path, {"Paper", -1});
    AERIS_EQ(loadAppearancePrefsFromIni(path).layout, 0);
}

AERIS_TEST(appearancePreservation) {
    TempDir dir;
    auto path = dir.path / "aeris.conf";
    std::ofstream(path, std::ios::binary) << "[other]\r\ntheme=keep\r\n[appearance]\r\n; comment\r\n"
                                             "theme = Light\r\nlayout=1\r\nextra=42\r\n[last]\r\nlayout=keep";
    auto old = loadAppearancePrefsFromIni(path);
    AERIS_EQ(old.theme, "Light");
    AERIS_EQ(old.layout, 1);
    saveAppearancePrefsToIni(path, {"Dark", 2});
    AERIS_EQ(contents(path), "[other]\r\ntheme=keep\r\n[appearance]\r\ntheme=Dark\r\nlayout=2\r\n"
                             "; comment\r\nextra=42\r\n[last]\r\nlayout=keep");
}

static void expectStorageError(std::function<void()> task, std::string_view message) {
    try {
        task();
        AERIS_FAIL("Expected storage error.");
    } catch (const Error &e) {
        AERIS_EQ(e.kind(), ErrorKind::Storage);
        AERIS_CHECK(e.message().find(message) != std::string::npos);
    }
}

#ifdef __linux__
namespace {
namespace bus = nuski::core::dbus;
using bus::Message;
using bus::Value;

struct SessionAddress {
    static constexpr auto name = "DBUS_SESSION_BUS_ADDRESS";
    std::optional<std::string> previous;

    explicit SessionAddress(const std::string &path) {
        if (auto old = std::getenv(name))
            previous = old;
        AERIS_CHECK(::setenv(name, ("unix:path=" + path).c_str(), 1) == 0);
    }
    ~SessionAddress() {
        if (previous)
            ::setenv(name, previous->c_str(), 1);
        else
            ::unsetenv(name);
    }
};

struct TestSocket {
    int fd;
    explicit TestSocket(int socket) : fd(socket) {
        AERIS_CHECK(fd >= 0);
    }
    TestSocket(const TestSocket &) = delete;
    TestSocket &operator=(const TestSocket &) = delete;
    ~TestSocket() {
        ::close(fd);
    }

    void listen(const std::string &path) const {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        AERIS_CHECK(path.size() < sizeof(address.sun_path));
        std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
        AERIS_CHECK(::bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0);
        AERIS_CHECK(::listen(fd, 1) == 0);
    }

    void send(ByteView data) const {
        AERIS_CHECK(!data.empty());
        while (!data.empty()) {
            auto n = ::send(fd, data.data(), data.size(), MSG_NOSIGNAL);
            AERIS_CHECK(n > 0);
            data = data.subspan(static_cast<std::size_t>(n));
        }
    }

    void expect(std::string_view expected) const {
        std::string data(expected.size(), '\0');
        AERIS_CHECK(::recv(fd, data.data(), data.size(), MSG_WAITALL) == static_cast<ssize_t>(data.size()));
        AERIS_EQ(data, expected);
    }
};

enum class WalletCase { Locked, MissingEntry, EmptySecretService };

struct MockBroker {
    WalletCase scenario;
    std::map<std::string, std::uint8_t> enabledFlags;
    int searches = 0, prechecks = 0, opens = 0, entryChecks = 0;

    explicit MockBroker(WalletCase test) : scenario(test) {}

    static Message absent(const Message &call) {
        auto reply = call.reply();
        reply.type = bus::Type::Error;
        reply.error = "org.freedesktop.DBus.Error.ServiceUnknown";
        return reply;
    }

    Message wallet(const Message &call) {
        AERIS_EQ(call.interface, "org.kde.KWallet");
        if (call.member == "isEnabled") {
            enabledFlags[call.destination] = call.flags;
            if (call.destination == "org.kde.kwalletd5")
                return absent(call);
            AERIS_EQ(call.destination, "org.kde.kwalletd6");
            return call.reply({Value::boolean(true)});
        }
        AERIS_EQ(call.destination, ":1.6");
        if (call.member == "networkWallet")
            return call.reply({Value::text("kdewallet")});
        if (call.member == "folderDoesNotExist" || call.member == "keyDoesNotExist") {
            ++prechecks;
            return call.reply({Value::boolean(scenario != WalletCase::MissingEntry)});
        }
        if (call.member == "open") {
            ++opens;
            AERIS_EQ(call.signature(), "sxs");
            AERIS_EQ(call.body.at(0).string, "kdewallet");
            AERIS_EQ(call.body.at(1).bits, 0u);
            AERIS_EQ(call.body.at(2).string, "com.cyberfracture.aeris");
            return call.reply({Value::integer(scenario == WalletCase::Locked ? -1 : 7)});
        }
        AERIS_EQ(call.member, "hasEntry");
        AERIS_EQ(call.body.at(0).asInt(), 7);
        ++entryChecks;
        return call.reply({Value::boolean(false)});
    }

    Message answer(const Message &call) {
        if (call.member == "Hello")
            return call.reply({Value::text(":1.1")});
        if (call.member == "OpenSession") {
            AERIS_EQ(call.destination, "org.freedesktop.secrets");
            if (scenario != WalletCase::EmptySecretService)
                return absent(call);
            return call.reply({Value::variant(Value::text("")), Value::text("/session", 'o')});
        }
        if (call.member == "SearchItems") {
            AERIS_EQ(call.destination, ":1.2");
            ++searches;
            return call.reply({Value::array("o"), Value::array("o")});
        }
        return wallet(call);
    }

    void serve(int listener) {
        pollfd pending{listener, POLLIN, 0};
        AERIS_CHECK(::poll(&pending, 1, 3000) == 1);
        TestSocket client(::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC));
        timeval timeout{3, 0};
        AERIS_CHECK(::setsockopt(client.fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0);
        client.expect(bus::externalAuth(::getuid()));
        client.send(asBytes("OK 0123456789abcdef0123456789abcdef\r\n"));
        client.expect(bus::beginSession);

        bus::StreamParser parser;
        Bytes buffer(4096);
        for (;;) {
            auto n = ::recv(client.fd, buffer.data(), buffer.size(), 0);
            if (n == 0)
                return;
            AERIS_CHECK(n > 0);
            std::vector<Message> calls;
            AERIS_CHECK(parser.feed(ByteView(buffer).first(static_cast<std::size_t>(n)), calls));
            for (const auto &call : calls) {
                auto reply = answer(call);
                reply.serial = call.serial;
                reply.sender = call.interface == "org.kde.KWallet" ? ":1.6" : ":1.2";
                if (call.member == "Hello" || reply.type == bus::Type::Error)
                    reply.sender = "org.freedesktop.DBus";
                client.send(bus::encode(reply));
            }
        }
    }

    void run(std::function<void()> operation) {
        TempDir dir;
        fs::permissions(dir.path, fs::perms::owner_all);
        auto path = (dir.path / "bus").string();
        TestSocket listener(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
        listener.listen(path);
        SessionAddress address(path);
        auto server = std::async(std::launch::async, [&] { serve(listener.fd); });
        operation();
        server.get();
    }
};

AERIS_TEST(lockedPrimaryKWallet) {
    SystemCredentials keys;
    for (bool remove : {false, true}) {
        MockBroker broker(WalletCase::Locked);
        broker.run([&] {
            if (remove)
                expectStorageError([&] { keys.remove("test"); }, "unavailable or locked");
            else
                expectStorageError([&] { keys.read("test"); }, "unavailable or locked");
        });
        AERIS_EQ(broker.prechecks, 0);
        AERIS_EQ(broker.opens, 1);
        AERIS_CHECK(!broker.enabledFlags.contains("org.kde.kwalletd5"));
    }
}

AERIS_TEST(kwalletd5NoAutoStartAfterMiss) {
    MockBroker broker(WalletCase::MissingEntry);
    broker.run([] { SystemCredentials{}.remove("test"); });
    AERIS_EQ(broker.opens, 1);
    AERIS_EQ(broker.entryChecks, 1);
    AERIS_CHECK((broker.enabledFlags.at("org.kde.kwalletd6") & 0x02) == 0);
    AERIS_CHECK((broker.enabledFlags.at("org.kde.kwalletd5") & 0x02) != 0);
}

AERIS_TEST(secondaryKWalletNoAutoStart) {
    MockBroker broker(WalletCase::EmptySecretService);
    broker.run([] { SystemCredentials{}.remove("test"); });
    AERIS_EQ(broker.searches, 1);
    AERIS_CHECK((broker.enabledFlags.at("org.kde.kwalletd6") & 0x02) != 0);
    AERIS_EQ(broker.prechecks, 1);
    AERIS_EQ(broker.opens, 0);
}
} // namespace
#endif

static void expectBusy() {
    expectStorageError([] { detail::runKeyringTask([] { return SecretPtr{}; }, 1s); }, "still processing");
}

AERIS_TEST(keyringBusy) {
    auto main = std::this_thread::get_id();
    auto worker = detail::runKeyringTask(
        [main] {
            AERIS_CHECK(std::this_thread::get_id() != main);
            expectBusy();
            return secret(Bytes(32, 1));
        },
        2s);
    AERIS_EQ(worker->bytes(), Bytes(32, 1));
}

AERIS_TEST(keyringTimeout) {
    std::promise<void> release;
    auto reply = secret(Bytes(32, 2));
    std::weak_ptr<const Secret> weak = reply;
    auto delayed = [ready = release.get_future().share(), key = std::move(reply)] {
        ready.wait();
        return key;
    };
    expectStorageError([&] { detail::runKeyringTask(std::move(delayed), 20ms); }, "did not respond");
    expectBusy();
    release.set_value();
    auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!weak.expired() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(1ms);
    AERIS_CHECK(weak.expired());
    auto fresh = detail::runKeyringTask([] { return secret(Bytes(32, 3)); }, 1s);
    AERIS_EQ(fresh->bytes(), Bytes(32, 3));
}

AERIS_MAIN()
