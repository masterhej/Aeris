#include "core/error.h"
#include "vault.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>

// The Windows SDK requires the Win32 types above before wincred.h.
#include <wincred.h>
#elif defined(__APPLE__)
#include <Security/Security.h>
#else
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <nuski/core/dbus_wire.h>
#include <poll.h>
#include <sodium.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace aeris {
namespace {
using Clock = std::chrono::steady_clock;
constexpr auto Timeout = std::chrono::seconds(25);
constexpr auto TimeoutMessage = "The system keyring did not respond. Unlock it and retry.";
constexpr auto BusyMessage =
    "The system keyring is still processing an earlier request. Unlock it and retry.";
constexpr auto Unavailable = "The system keyring is unavailable or locked. Unlock it and retry.";

void check(bool ok) {
    if (!ok)
        throw Error(Unavailable, ErrorKind::Storage);
}

enum class Operation { Read, Write, Remove };
struct Request {
    Operation op;
    std::string id;
    SecretPtr key;
    Clock::time_point deadline;
};

using Task = std::function<SecretPtr()>;
class KeyringGate {
    enum class State { Idle, InFlight, TimedOutDraining };
    struct Shared {
        std::mutex mutex;
        std::condition_variable changed;
        State state = State::Idle;
        Task pending;
        SecretPtr result;
        std::exception_ptr failure;
        bool done = false;
        bool stopping = false;
    };
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();

    static void execute(Shared &s, Task task) {
        SecretPtr result;
        std::exception_ptr failure;
        try {
            result = task();
        } catch (...) {
            failure = std::current_exception();
        }
        task = {};
        std::lock_guard lock(s.mutex);
        if (s.state == State::TimedOutDraining) {
            // Destroy late replies (Secret wipes its bytes) before admitting another mutation.
            result.reset();
            s.state = State::Idle;
        } else {
            s.result = std::move(result);
            s.failure = failure;
            s.done = true;
        }
        s.changed.notify_all();
    }

    static void work(std::shared_ptr<Shared> s) {
        for (;;) {
            std::unique_lock lock(s->mutex);
            s->changed.wait(lock, [&] { return s->stopping || s->pending; });
            if (s->stopping)
                return;
            auto task = std::exchange(s->pending, {});
            if (s->state == State::TimedOutDraining) {
                s->state = State::Idle;
                continue;
            }
            lock.unlock();
            execute(*s, std::move(task));
        }
    }
    std::thread worker_{work, shared_};

  public:
    ~KeyringGate() {
        std::unique_lock lock(shared_->mutex);
        shared_->stopping = true;
        const bool draining = shared_->state == State::TimedOutDraining;
        shared_->changed.notify_all();
        lock.unlock();
        // Native dialogs can outlive shutdown. The worker owns its state until it returns.
        if (draining)
            worker_.detach();
        else
            worker_.join();
    }

    SecretPtr run(Task task, Clock::time_point deadline) {
        auto &s = *shared_;
        std::unique_lock lock(s.mutex);
        if (s.state != State::Idle)
            throw Error(BusyMessage, ErrorKind::Storage);
        s.state = State::InFlight;
        s.pending = std::move(task);
        s.done = false;
        s.changed.notify_all();
        if (!s.changed.wait_until(lock, deadline, [&] { return s.done; })) {
            s.state = State::TimedOutDraining;
            throw Error(TimeoutMessage, ErrorKind::Storage);
        }
        s.state = State::Idle;
        if (s.failure)
            std::rethrow_exception(std::exchange(s.failure, {}));
        return std::move(s.result);
    }
};

KeyringGate &gate() {
    static KeyringGate instance;
    return instance;
}

#ifdef _WIN32
constexpr wchar_t Service[] = L"com.cyberfracture.aeris";

SecretPtr readTarget(const std::wstring &target) {
    PCREDENTIALW data = nullptr;
    if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &data)) {
        check(GetLastError() == ERROR_NOT_FOUND);
        return {};
    }
    auto release = [](PCREDENTIALW p) {
        if (p->CredentialBlob)
            SecureZeroMemory(p->CredentialBlob, p->CredentialBlobSize);
        CredFree(p);
    };
    std::unique_ptr<CREDENTIALW, decltype(release)> guard(data, release);
    check(data->CredentialBlobSize == 32 && data->CredentialBlob);
    return secret(Bytes(data->CredentialBlob, data->CredentialBlob + 32));
}

bool eraseTarget(const std::wstring &target) {
    return CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
}

std::wstring credentialId(const std::string &id) {
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, id.c_str(), -1, nullptr, 0);
    check(count > 1);
    std::wstring result(count, L'\0');
    check(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, id.c_str(), -1, result.data(), count) == count);
    result.pop_back();
    return result;
}

SecretPtr native(const Request &r) {
    auto legacy = credentialId(r.id);
    auto target = legacy + L"@" + Service;
    if (r.op == Operation::Read) {
        if (auto key = readTarget(target))
            return key;
        return readTarget(legacy);
    }
    if (r.op == Operation::Remove) {
        bool current = eraseTarget(target);
        bool old = eraseTarget(legacy);
        check(current && old);
        return {};
    }
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    credential.TargetName = target.data();
    credential.UserName = const_cast<wchar_t *>(Service);
    credential.CredentialBlobSize = 32;
    credential.CredentialBlob = const_cast<BYTE *>(r.key->bytes().data());
    check(CredWriteW(&credential, 0));
    return {};
}

#elif defined(__APPLE__)
template <class T> using Owned = std::unique_ptr<std::remove_pointer_t<T>, decltype(&CFRelease)>;

auto dictionary() {
    Owned<CFMutableDictionaryRef> dict(CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                                                 &kCFTypeDictionaryValueCallBacks),
                                       CFRelease);
    check(dict != nullptr);
    return dict;
}

SecretPtr readItem(CFMutableDictionaryRef query) {
    CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
    CFTypeRef value = nullptr;
    auto status = SecItemCopyMatching(query, &value);
    Owned<CFTypeRef> item(value, CFRelease);
    check(status == errSecSuccess && value && CFGetTypeID(value) == CFDataGetTypeID());
    auto data = static_cast<CFDataRef>(value);
    check(CFDataGetLength(data) == 32);
    auto bytes = CFDataGetBytePtr(data);
    return secret(Bytes(bytes, bytes + 32));
}

void writeItem(CFMutableDictionaryRef query, ByteView key) {
    Owned<CFDataRef> data(CFDataCreateWithBytesNoCopy(nullptr, key.data(), 32, kCFAllocatorNull), CFRelease);
    check(data != nullptr);
    auto update = dictionary();
    CFDictionarySetValue(update.get(), kSecValueData, data.get());
    auto status = SecItemUpdate(query, update.get());
    if (status == errSecItemNotFound) {
        CFDictionarySetValue(query, kSecValueData, data.get());
        status = SecItemAdd(query, nullptr);
    }
    check(status == errSecSuccess);
}

SecretPtr native(const Request &r) {
    auto query = dictionary();
    Owned<CFStringRef> account(CFStringCreateWithCString(nullptr, r.id.c_str(), kCFStringEncodingUTF8),
                               CFRelease);
    check(account != nullptr);
    CFDictionarySetValue(query.get(), kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query.get(), kSecAttrService, CFSTR("com.cyberfracture.aeris"));
    CFDictionarySetValue(query.get(), kSecAttrAccount, account.get());
    if (r.op == Operation::Read)
        return readItem(query.get());
    if (r.op == Operation::Write)
        writeItem(query.get(), r.key->view());
    else {
        auto status = SecItemDelete(query.get());
        check(status == errSecSuccess || status == errSecItemNotFound);
    }
    return {};
}
#else
namespace bus = nuski::core::dbus;
using V = bus::Value;
using Args = std::vector<V>;
using Message = bus::Message;
constexpr auto Service = "com.cyberfracture.aeris";
constexpr auto BusName = "org.freedesktop.DBus";
constexpr auto BusPath = "/org/freedesktop/DBus";
constexpr auto Prompt = "org.freedesktop.Secret.Prompt";

bus::UnixAddress address() {
    if (const char *env = std::getenv("DBUS_SESSION_BUS_ADDRESS"); env != nullptr) {
        check(*env != '\0');
        auto parsed = bus::parseUnixAddress(env);
        check(parsed.has_value());
        return *parsed;
    }
    auto dir = std::getenv("XDG_RUNTIME_DIR");
    check(dir && *dir == '/');
    return {std::string(dir) + "/bus", false};
}

void before(Clock::time_point deadline) {
    if (Clock::now() >= deadline)
        throw Error(TimeoutMessage, ErrorKind::Storage);
}

struct Socket {
    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    ~Socket() {
        if (fd >= 0)
            ::close(fd);
    }

    void ready(short events, Clock::time_point deadline) const {
        pollfd p{fd, events, 0};
        for (;;) {
            before(deadline);
            auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
            int result = ::poll(&p, 1, static_cast<int>(std::max<std::int64_t>(0, remaining.count())));
            if (!result || (result < 0 && errno == EINTR))
                continue;
            check(result > 0 && (p.revents & events));
            return;
        }
    }

    void finishConnect(Clock::time_point deadline) const {
        ready(POLLOUT, deadline);
        int error = 0;
        socklen_t size = sizeof(error);
        check(::getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0);
    }

    void connectBus(Clock::time_point deadline) const {
        auto endpoint = address();
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        check(fd >= 0 && endpoint.name.size() < sizeof(addr.sun_path));
        std::memcpy(addr.sun_path + (endpoint.abstract ? 1 : 0), endpoint.name.data(), endpoint.name.size());
        auto length = offsetof(sockaddr_un, sun_path) + endpoint.name.size() + 1;
        for (;;) {
            before(deadline);
            if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), static_cast<socklen_t>(length)) == 0 ||
                errno == EISCONN)
                return;
            if (errno == EINTR)
                continue;
            // A full Unix socket backlog leaves no connection pending to poll.
            if (errno == EAGAIN) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            check(errno == EINPROGRESS || errno == EALREADY);
            return finishConnect(deadline);
        }
    }
};

class Wire {
    Socket socket_;
    Clock::time_point deadline_;
    bus::StreamParser parser_;
    std::vector<Message> inbox_;

    std::size_t receive(std::span<std::uint8_t> bytes) const {
        for (;;) {
            socket_.ready(POLLIN, deadline_);
            auto n = ::recv(socket_.fd, bytes.data(), bytes.size(), 0);
            if (n < 0 && (errno == EINTR || errno == EAGAIN))
                continue;
            check(n > 0);
            return static_cast<std::size_t>(n);
        }
    }

    void authenticate() {
        send(asBytes(bus::externalAuth(::getuid())));
        std::string response;
        while (!response.ends_with("\r\n")) {
            check(response.size() < 256);
            std::uint8_t c{};
            receive({&c, 1});
            response.push_back(static_cast<char>(c));
        }
        check(bus::authAccepted(response));
        send(asBytes(bus::beginSession));
    }

  public:
    explicit Wire(Clock::time_point deadline) : deadline_(deadline) {
        socket_.connectBus(deadline_);
        authenticate();
    }

    void send(ByteView bytes) const {
        check(!bytes.empty());
        while (!bytes.empty()) {
            socket_.ready(POLLOUT, deadline_);
            auto n = ::send(socket_.fd, bytes.data(), bytes.size(), MSG_NOSIGNAL);
            if (n < 0 && (errno == EINTR || errno == EAGAIN))
                continue;
            check(n > 0);
            bytes = bytes.subspan(static_cast<std::size_t>(n));
        }
    }

    Message next() {
        before(deadline_);
        while (inbox_.empty()) {
            Bytes bytes(4096);
            auto n = receive(bytes);
            bool ok = parser_.feed(ByteView(bytes).first(n), inbox_);
            wipe(bytes);
            check(ok);
        }
        auto message = std::move(inbox_.front());
        inbox_.erase(inbox_.begin());
        return message;
    }
};

// Only an absent service during discovery permits switching providers.
struct Absent {};
bool absent(const Message &error) {
    return error.sender == BusName && (error.error == "org.freedesktop.DBus.Error.ServiceUnknown" ||
                                       error.error == "org.freedesktop.DBus.Error.NameHasNoOwner");
}

void wipeBytes(Args &values) {
    for (auto &value : values) {
        if (value.signature == "y")
            sodium_memzero(&value.bits, sizeof(value.bits));
        else if (!value.items.empty())
            wipeBytes(value.items);
    }
}

Secret encodeFrame(Message &message) {
    struct Cleanup {
        Args &body;
        ~Cleanup() {
            wipeBytes(body);
        }
    } cleanup{message.body};
    return Secret(bus::encode(message));
}

class Bus {
    Wire wire_;
    std::uint32_t serial_ = 0;
    std::string promptPath_;
    std::string promptOwner_;
    std::optional<Message> completed_;

    bool completion(const Message &m) const {
        return m.type == bus::Type::Signal && m.sender == promptOwner_ && m.path == promptPath_ &&
               m.interface == Prompt && m.member == "Completed";
    }

    Message reply() {
        for (;;) {
            auto m = wire_.next();
            if (completion(m))
                completed_ = std::move(m);
            else if (m.replySerial == serial_ && (m.type == bus::Type::Error || m.type == bus::Type::Return))
                return m;
        }
    }

  public:
    explicit Bus(Clock::time_point deadline) : wire_(deadline) {
        call(Message::call(BusName, BusPath, BusName, "Hello"), "s");
    }

    Message call(Message m, std::string_view expected, bool discovery = false) {
        m.serial = ++serial_;
        auto frame = encodeFrame(m);
        wire_.send(frame.view());
        auto answer = reply();
        if (answer.type == bus::Type::Error && discovery && absent(answer))
            throw Absent{};
        check(answer.type == bus::Type::Return && answer.signature() == expected);
        if (m.destination.starts_with(':'))
            check(answer.sender == m.destination);
        return answer;
    }

    V prompt(const std::string &owner, const std::string &path) {
        check(path != "/");
        auto rule = "type='signal',sender='" + owner + "',interface='" + Prompt +
                    "',member='Completed',path='" + path + "'";
        call(Message::call(BusName, BusPath, BusName, "AddMatch", {V::text(rule)}), "");
        promptOwner_ = owner;
        promptPath_ = path;
        completed_.reset();
        // Completed can precede the method return, including in the same receive buffer.
        call(Message::call(owner, path, Prompt, "Prompt", {V::text("")}), "");
        while (!completed_) {
            auto m = wire_.next();
            if (completion(m))
                completed_ = std::move(m);
        }
        promptPath_.clear();
        check(completed_->signature() == "bv" && !completed_->body[0].bits);
        return std::move(completed_->body[1].items.at(0));
    }
};

V object(const std::string &path) {
    return V::text(path, 'o');
}

V byteArray(ByteView bytes) {
    Args items;
    items.reserve(bytes.size());
    for (auto byte : bytes)
        items.push_back(V::number('y', byte));
    return V::array("y", std::move(items));
}

SecretPtr extract(V &array, std::size_t count) {
    struct Wipe {
        V &v;
        ~Wipe() {
            wipeBytes(v.items);
        }
    } guard{array};
    check(array.signature == "ay" && array.items.size() == count);
    Bytes data;
    data.reserve(count);
    for (auto &v : array.items) {
        data.push_back(static_cast<std::uint8_t>(v.bits));
        sodium_memzero(&v.bits, sizeof(v.bits));
    }
    return secret(std::move(data));
}

constexpr auto SecretName = "org.freedesktop.secrets";
constexpr auto Root = "/org/freedesktop/secrets";
constexpr auto Default = "/org/freedesktop/secrets/aliases/default";
constexpr auto ServiceInterface = "org.freedesktop.Secret.Service";
constexpr auto Item = "org.freedesktop.Secret.Item";

V attribute(std::string name, std::string value) {
    return {"{ss}", 0, {}, {V::text(std::move(name)), V::text(std::move(value))}};
}

V attributes(const std::string &id) {
    return V::array("{ss}", {attribute("xdg:schema", "org.qt.keychain"), attribute("server", Service),
                             attribute("user", id), attribute("type", "base64")});
}

class SecretService {
    Bus &bus_;
    std::string owner_, session_;

    Args call(const std::string &path, const char *iface, const char *method, Args args,
              const char *expected) {
        return bus_.call(Message::call(owner_, path, iface, method, std::move(args)), expected).body;
    }

    void unlock(const std::string &path) {
        auto reply = call(Root, ServiceInterface, "Unlock", {V::array("o", {object(path)})}, "aoo");
        if (reply[1].string == "/") {
            check(!reply[0].items.empty());
            return;
        }
        auto result = bus_.prompt(owner_, reply[1].string);
        check(result.signature == "ao" && !result.items.empty());
    }

    SecretPtr read(const std::string &path) {
        auto reply = call(path, Item, "GetSecret", {object(session_)}, "(oayays)");
        auto &fields = reply[0].items;
        check(fields.at(0).string == session_ && fields.at(1).items.empty());
        auto encoded = extract(fields.at(2), 44);
        return secret(crypto::base64(asStringView(encoded->view())));
    }

    void erase(const std::string &path) {
        auto reply = call(path, Item, "Delete", {}, "o");
        if (reply[0].string != "/")
            bus_.prompt(owner_, reply[0].string);
    }

  public:
    explicit SecretService(Bus &bus) : bus_(bus) {
        auto open = Message::call(SecretName, Root, ServiceInterface, "OpenSession",
                                  {V::text("plain"), V::variant(V::text(""))});
        auto reply = bus_.call(std::move(open), "vo", true);
        owner_ = reply.sender;
        session_ = reply.body[1].string;
        check(owner_.starts_with(':') && session_ != "/");
    }

    void write(const Request &r) {
        unlock(Default);
        auto properties =
            V::array("{sv}", {V::entry("org.freedesktop.Secret.Item.Label", V::text(Service)),
                              V::entry("org.freedesktop.Secret.Item.Attributes", attributes(r.id))});
        auto encoded = secretFromString(crypto::toBase64(r.key->view()));
        // Build the secret in place to avoid initializer-list copies of the key bytes.
        Args fields{object(session_), V::array("y"), V::array("y"), V::text("text/plain")};
        Args args{std::move(properties), V::structure(std::move(fields)), V::boolean(true)};
        args[1].items[2] = byteArray(encoded->view());
        auto reply = call(Default, "org.freedesktop.Secret.Collection", "CreateItem", std::move(args), "oo");
        if (reply[1].string == "/") {
            check(reply[0].string != "/");
            return;
        }
        auto result = bus_.prompt(owner_, reply[1].string);
        check(result.signature == "o" && result.string != "/");
    }

    bool find(const Request &r, SecretPtr &key) {
        auto reply = call(Root, ServiceInterface, "SearchItems", {attributes(r.id)}, "aoao");
        auto &available = reply[0].items;
        auto &locked = reply[1].items;
        if (available.empty() && locked.empty())
            return false;
        if (r.op == Operation::Read && !available.empty()) {
            key = read(available.front().string);
            return true;
        }
        for (const auto &item : available)
            erase(item.string);
        for (const auto &item : locked) {
            unlock(item.string);
            if (r.op == Operation::Read) {
                key = read(item.string);
                return true;
            }
            erase(item.string);
        }
        return true;
    }
};

constexpr auto WalletInterface = "org.kde.KWallet";
constexpr std::uint8_t NoAutoStart = 0x02;
class Wallet {
    Bus &bus_;
    std::string path_, owner_;
    bool runningOnly_;
    int handle_ = -1;

    V call(const char *method, Args args, const char *expected) {
        auto message = Message::call(owner_, path_, WalletInterface, method, std::move(args));
        auto reply = bus_.call(std::move(message), expected);
        return std::move(reply.body.front());
    }

    V folder(const char *method) {
        return call(method, {V::integer(handle_), V::text(Service), V::text(Service)}, "b");
    }

    Args entry(const Request &r) const {
        return {V::integer(handle_), V::text(Service), V::text(r.id), V::text(Service)};
    }

    bool missing(const V &wallet, const std::string &id) {
        return call("folderDoesNotExist", {wallet, V::text(Service)}, "b").bits ||
               call("keyDoesNotExist", {wallet, V::text(Service), V::text(id)}, "b").bits;
    }

    bool open(const Request &r) {
        auto wallet = call("networkWallet", {}, "s");
        check(!wallet.string.empty());
        // A locked primary wallet can report missing entries until it is opened.
        if (r.op != Operation::Write && runningOnly_ && missing(wallet, r.id))
            return false;
        handle_ = call("open", {wallet, V::number('x', 0), V::text(Service)}, "i").asInt();
        check(handle_ >= 0);
        return true;
    }

    SecretPtr read(const Request &r) {
        auto type = call("entryType", entry(r), "i").asInt();
        if (type == 1) {
            auto password = call("readPassword", entry(r), "s");
            auto encoded = secretFromString(std::move(password.string));
            return secret(crypto::base64(asStringView(encoded->view())));
        }
        check(type == 2);
        auto bytes = call("readEntry", entry(r), "ay");
        return extract(bytes, 32);
    }

  public:
    Wallet(Bus &bus, const std::string &daemon, bool runningOnly)
        : bus_(bus), path_("/modules/" + daemon), runningOnly_(runningOnly) {
        auto query = Message::call("org.kde." + daemon, path_, WalletInterface, "isEnabled");
        if (runningOnly_)
            query.flags |= NoAutoStart;
        auto reply = bus_.call(std::move(query), "b", true);
        if (!reply.body.front().bits)
            throw Absent{};
        owner_ = reply.sender;
        check(owner_.starts_with(':'));
    }

    // An empty optional means the daemon has no matching entry. A successful
    // write or removal returns an engaged optional with no secret.
    std::optional<SecretPtr> run(const Request &r) {
        if (!open(r))
            return std::nullopt;
        if (r.op == Operation::Write) {
            check(folder("hasFolder").bits || folder("createFolder").bits);
            auto args = entry(r);
            args.insert(args.end() - 1, byteArray(r.key->view()));
            check(call("writeEntry", std::move(args), "i").asInt() == 0);
            return SecretPtr{};
        }
        if (!call("hasEntry", entry(r), "b").bits)
            return std::nullopt;
        if (r.op == Operation::Read)
            return read(r);
        check(call("removeEntry", entry(r), "i").asInt() == 0);
        return SecretPtr{};
    }
};

SecretPtr fallback(Bus &bus, const Request &r, bool missing) {
    // Once any provider reports a miss, probe only already-running wallets.
    for (auto daemon : {"kwalletd6", "kwalletd5"}) {
        try {
            if (auto result = Wallet(bus, daemon, missing).run(r))
                return *result;
            missing = true;
        } catch (const Absent &) {
            // A locked wallet or a transport error propagates to the caller.
        }
    }
    check(missing && r.op == Operation::Remove);
    return {};
}

SecretPtr native(const Request &r) {
    Bus bus(r.deadline);
    try {
        SecretService service(bus);
        if (r.op == Operation::Write) {
            service.write(r);
            return {};
        }
        SecretPtr key;
        if (service.find(r, key))
            return key;
    } catch (const Absent &) {
        return fallback(bus, r, false);
    }
    return fallback(bus, r, true);
}
#endif

SecretPtr run(Operation op, std::string_view id, SecretPtr key = {}) {
    check(!id.empty() && id.find('\0') == id.npos);
    auto deadline = Clock::now() + Timeout;
    Request request{op, std::string(id), std::move(key), deadline};
    return gate().run(
        [r = std::move(request)] {
            try {
                auto result = native(r);
                if (r.op == Operation::Read)
                    check(result && result->view().size() == 32);
                return result;
            } catch (const Error &e) {
                if (e.kind() == ErrorKind::Storage)
                    throw;
                throw Error(Unavailable, ErrorKind::Storage);
            }
        },
        deadline);
}
} // namespace

// Exercise the same process-wide gate without touching a user's credentials.
namespace detail {
SecretPtr runKeyringTask(std::function<SecretPtr()> task, std::chrono::milliseconds timeout) {
    return gate().run(std::move(task), Clock::now() + timeout);
}
} // namespace detail

SecretPtr SystemCredentials::read(std::string_view id) {
    return run(Operation::Read, id);
}

void SystemCredentials::write(std::string_view id, ByteView key) {
    check(key.size() == 32);
    run(Operation::Write, id, secret(Bytes(key.begin(), key.end())));
}

void SystemCredentials::remove(std::string_view id) {
    if (!id.empty())
        run(Operation::Remove, id);
}
} // namespace aeris
