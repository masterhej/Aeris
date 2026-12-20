#include "vault.h"
#include "core/error.h"
#include "core/utf8.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <nuski/core/json.h>

namespace aeris {
namespace {
using Json = nuski::core::JsonValue;
using Object = Json::Object;
using Array = Json::Array;
constexpr auto Snapshot = "vault.json";
constexpr auto Journal = "transaction.json";
constexpr std::size_t MaxPlain = 16 * 1024 * 1024;
constexpr std::size_t MaxEntries = 10000;

std::string newId() {
    auto bytes = crypto::random(16);
    bytes[6] = (bytes[6] & 0x0f) | 0x40;
    bytes[8] = (bytes[8] & 0x3f) | 0x80;
    auto hex = crypto::toHex(bytes);
    for (auto offset : {8, 13, 18, 23})
        hex.insert(offset, 1, '-');
    return hex;
}

bool validId(std::string_view id) {
    if (id.size() != 36 || id == "00000000-0000-0000-0000-000000000000")
        return false;
    constexpr std::string_view hex = "0123456789abcdefABCDEF";
    for (std::size_t i = 0; i < id.size(); ++i) {
        const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? id[i] != '-' : hex.find(id[i]) == hex.npos)
            return false;
    }
    return true;
}

template <class T> const T &get(const Json &value) {
    auto ptr = value.getIf<T>();
    require(ptr != nullptr, "Invalid vault field type.");
    return *ptr;
}

const Json &field(const Object &o, const char *name) {
    auto it = o.find(name);
    require(it != o.end(), "Missing vault field.");
    return it->second;
}

const std::string &text(const Object &o, const char *name) {
    return get<std::string>(field(o, name));
}

int number(const Object &o, const char *name, int limit) {
    const auto &value = field(o, name);
    constexpr auto message = "Invalid stored numeric field.";
    if (auto d = value.getIf<double>()) {
        require(*d >= 0 && *d <= limit && std::floor(*d) == *d, message);
        return static_cast<int>(*d);
    }
    std::int64_t n = 0;
    if (auto s = value.getIf<std::string>()) {
        const auto end = s->data() + s->size();
        auto result = std::from_chars(s->data(), end, n);
        require(result.ec == std::errc{} && result.ptr == end, message);
    } else {
        n = get<std::int64_t>(value);
    }
    require(n >= 0 && n <= limit, message);
    return static_cast<int>(n);
}

Object parse(ByteView bytes, std::size_t limit = MaxPlain) {
    require(bytes.size() <= limit && utf8::isValid(bytes), "Invalid vault size or UTF-8.");
    auto doc = Json::parse(utf8::stripBom(asStringView(bytes)));
    require(doc && doc->getIf<Object>(), "Malformed vault JSON.");
    return std::move(*doc->getIf<Object>());
}

const std::string &idOf(const Object &o) {
    auto &id = text(o, "key");
    require(validId(id), "Malformed vault credential identifier.");
    return id;
}

Object envelope(ByteView bytes) {
    auto o = parse(bytes, 2 * MaxPlain);
    require(number(o, "version", std::numeric_limits<int>::max()) == 1,
            "Unsupported encrypted vault version.");
    idOf(o);
    return o;
}

// The parser and serializer own copies of Base64 secrets independently of
// the plaintext buffer. Clear those copies even if an entry is rejected.
struct PlainDocument {
    Json doc;

    ~PlainDocument() {
        auto &object = *doc.getIf<Object>();
        auto it = object.find("entries");
        if (it == object.end())
            return;
        auto array = it->second.getIf<Array>();
        if (!array)
            return;
        for (auto &entry : *array)
            clearSecret(entry);
    }

    static void clearSecret(Json &entry) {
        auto object = entry.getIf<Object>();
        if (!object)
            return;
        auto it = object->find("secret");
        if (it != object->end())
            if (auto value = it->second.getIf<std::string>())
                wipe(*value);
    }
};

SecretPtr encode(const Entries &entries) {
    PlainDocument plainDoc{Object{{"version", 1}, {"entries", Array{}}}};
    auto &values = *plainDoc.doc.getIf<Object>()->at("entries").getIf<Array>();
    values.reserve(entries.size());
    for (const auto &e : entries) {
        require(e != nullptr, "Missing vault entry.");
        values.emplace_back(Object{{"issuer", e->issuer},
                                   {"account", e->account},
                                   {"algorithm", e->algorithm},
                                   {"digits", e->digits},
                                   {"period", e->period},
                                   {"steam", e->type == TokenType::Steam}});
        values.back().getIf<Object>()->emplace("secret", crypto::toBase64(e->key->view()));
    }
    auto plain = secretFromString(plainDoc.doc.serialize());
    require(plain->view().size() <= MaxPlain, "Collection exceeds supported vault size.");
    return plain;
}

EntryPtr decodeEntry(const Object &o) {
    auto steam = o.find("steam");
    const bool isSteam = steam != o.end() && get<bool>(steam->second);
    return std::make_shared<Entry>(text(o, "issuer"), text(o, "account"), crypto::base64(text(o, "secret")),
                                   text(o, "algorithm"), number(o, "digits", 10), number(o, "period", 86400),
                                   isSteam ? TokenType::Steam : TokenType::Totp);
}

Entries decode(ByteView plain) {
    PlainDocument plainDoc{parse(plain)};
    auto &o = get<Object>(plainDoc.doc);
    require(number(o, "version", std::numeric_limits<int>::max()) == 1, "Unsupported vault content version.");
    const auto &array = get<Array>(field(o, "entries"));
    require(!array.empty() && array.size() <= MaxEntries, "Invalid vault entry count.");
    Entries entries;
    for (const auto &v : array)
        entries.push_back(decodeEntry(get<Object>(v)));
    return entries;
}

std::string encrypt(const Entries &entries, const std::string &id, ByteView key) {
    auto nonce = crypto::random(12);
    auto plain = encode(entries);
    auto cipher = crypto::seal(plain->view(), key, nonce, asBytes("Aeris/v1/" + id));
    return Json(Object{{"version", 1},
                       {"key", id},
                       {"nonce", crypto::toBase64(nonce)},
                       {"cipher", crypto::toBase64(cipher)}})
        .serialize();
}

std::vector<std::string> transactionKeys(const Object &o) {
    require(number(o, "version", std::numeric_limits<int>::max()) == 1, "Unsupported transaction version.");
    get<bool>(field(o, "deleting"));
    auto &keys = get<Array>(field(o, "keys"));
    require(keys.size() <= 2, "Invalid transaction journal.");
    std::vector<std::string> ids;
    for (const auto &v : keys) {
        auto &key = get<std::string>(v);
        require(validId(key), "Invalid transaction credential.");
        ids.push_back(key);
    }
    return ids;
}
} // namespace

VaultStore::VaultStore(std::shared_ptr<CredentialStore> c, std::shared_ptr<SnapshotFiles> f)
    : credentials_(std::move(c)), files_(std::move(f)) {}

std::string VaultStore::activeId() {
    auto bytes = files_->read(Snapshot);
    if (bytes.empty())
        return {};
    return idOf(envelope(bytes));
}

void VaultStore::journal(std::string_view oldId, std::string_view newId, bool deleting) {
    Array ids;
    if (!oldId.empty())
        ids.emplace_back(oldId);
    if (!newId.empty())
        ids.emplace_back(newId);
    Json doc = Object{{"version", 1}, {"keys", std::move(ids)}, {"deleting", deleting}};
    files_->write(Journal, asBytes(doc.serialize()));
}

void VaultStore::retire(const std::vector<std::string> &ids, std::string_view keep) {
    for (const auto &id : ids)
        if (!id.empty() && id != keep)
            credentials_->remove(id);
    files_->remove(Journal);
}

void VaultStore::recover() {
    auto bytes = files_->read(Journal);
    if (bytes.empty())
        return;
    auto o = parse(bytes);
    auto ids = transactionKeys(o);
    if (get<bool>(field(o, "deleting"))) {
        files_->remove(Snapshot);
        retire(ids, {});
    } else
        retire(ids, activeId());
}

VaultResult VaultStore::load() {
    recover();
    auto bytes = files_->read(Snapshot);
    if (bytes.empty())
        return {};
    auto o = envelope(bytes);
    auto &id = idOf(o);
    auto key = credentials_->read(id);
    require(key != nullptr, "Missing vault credential.");
    auto plain = secret(crypto::open(crypto::base64(text(o, "cipher")), key->view(),
                                     crypto::base64(text(o, "nonce")), asBytes("Aeris/v1/" + id)));
    return {decode(plain->view()), {}};
}

VaultResult VaultStore::replace(const Entries &entries) {
    require(!entries.empty() && entries.size() <= MaxEntries,
            "Cannot replace with an empty or oversized collection.");
    recover();
    auto old = activeId();
    auto id = newId();
    auto key = secret(crypto::random(32));
    auto bytes = encrypt(entries, id, key->view());
    journal(old, id);
    std::string warning;
    try {
        credentials_->write(id, key->view());
        auto staged = credentials_->read(id);
        require(staged && staged->bytes() == key->bytes(),
                "The system keyring did not retain the staged key. Existing accounts have been kept.");
        files_->write(Snapshot, asBytes(bytes));
    } catch (...) {
        // A directory-sync failure may follow a successful atomic rename.
        if (activeId() != id) {
            try {
                recover();
            } catch (...) {
                // Leave the journal for the next attempt.
            }
            throw;
        }
        warning = "Replacement committed, but directory synchronization failed. Retry to verify the saved "
                  "collection.";
    }
    try {
        retire({old, id}, id);
    } catch (const Error &) {
        return {entries,
                "Replacement saved. Old credential cleanup is pending; unlock the keyring and retry."};
    }
    return {entries, warning};
}

void VaultStore::clear() {
    std::vector<std::string> ids;
    auto pending = files_->read(Journal);
    if (!pending.empty())
        ids = transactionKeys(parse(pending));
    auto snapshot = files_->read(Snapshot);
    if (!snapshot.empty())
        ids.push_back(idOf(parse(snapshot, 2 * MaxPlain)));
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    require(ids.size() <= 2, "Unexpected vault transaction state.");
    ids.resize(2);
    journal(ids[0], ids[1], true);
    files_->remove(Snapshot);
    retire(ids, {});
}
} // namespace aeris
