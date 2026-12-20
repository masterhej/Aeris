#include <nuski/core/json.h>

// Provide the names expected by helpers.h for Nuski versions with nested JSON types.
namespace nuski::core {
using JsonObject = JsonValue::Object;
using JsonArray = JsonValue::Array;
} // namespace nuski::core

#include "helpers.h"

namespace aeris::imports {

static const JsonValue &field(const JsonObject &o, const char *name) {
    static const JsonValue missing;
    auto it = o.find(name);
    return it == o.end() ? missing : it->second;
}

static Bytes tagged(Bytes cipher, const JsonObject &params) {
    auto tag = crypto::hex(string(params, "tag"));
    cipher.insert(cipher.end(), tag.begin(), tag.end());
    return cipher;
}

static Bytes aegisDecrypt(const JsonObject &o, const ImportOptions &options) {
    const auto &h = object(field(o, "header"));
    const auto &keySlots = array(field(h, "slots"));
    require(keySlots.size() <= 8, "Too many Aegis key slots.");
    const auto &pw = password(options);
    for (const auto &v : keySlots) {
        const auto &slot = object(v);
        if (number(slot, "type", -1) != 1)
            continue;
        auto key = crypto::scrypt(pw, crypto::hex(string(slot, "salt")), std::uint64_t(number(slot, "n", 0)),
                                  std::uint64_t(number(slot, "r", 0)), std::uint64_t(number(slot, "p", 0)));
        const auto &kp = object(field(slot, "key_params"));
        SecretPtr master;
        try {
            master = secret(crypto::open(tagged(crypto::hex(string(slot, "key")), kp), key->bytes(),
                                         crypto::hex(string(kp, "nonce"))));
        } catch (const Error &) {
            continue;
        }
        const auto &params = object(field(h, "params"));
        return crypto::open(tagged(crypto::base64(string(o, "db")), params), master->bytes(),
                            crypto::hex(string(params, "nonce")));
    }
    throw Error("Wrong password, damaged vault, or no password slot in Aegis export.");
}

static ImportResult aegisDatabase(const JsonObject &db) {
    const auto version = number(db, "version", -1);
    require(version >= 1 && version <= 3, "Unsupported Aegis database version.");
    ImportResult r;
    r.source = "Aegis";
    for (const auto &v : array(field(db, "entries"))) {
        const auto &e = object(v);
        const auto &info = object(field(e, "info"));
        auto type = string(e, "type");
        auto d = number(info, "digits", defaultDigits(type)), p = number(info, "period", 30);
        require(d <= 10 && p <= 86400, "OTP parameters exceed supported limits.");
        append(r, type, string(e, "issuer"), string(e, "name"), string(info, "secret"),
               string(info, "algo", "SHA1"), int(d), int(p));
    }
    return r;
}

ImportResult aegis(const JsonObject &o, const ImportOptions &options) {
    require(number(o, "version", -1) == 1, "Unsupported Aegis format version.");
    const auto &db = field(o, "db");
    if (!db.getIf<std::string>())
        return aegisDatabase(object(db));
    Secret plain(aegisDecrypt(o, options));
    return aegisDatabase(object(json(plain.view())));
}

static JsonValue decryptTwofas(std::string_view encoded, const ImportOptions &options) {
    const auto first = encoded.find(':');
    const auto last = encoded.rfind(':');
    require(first < last && encoded.find(':', first + 1) == last, "Malformed encrypted 2FAS export.");
    auto salt = crypto::base64(encoded.substr(first + 1, last - first - 1));
    auto key = crypto::pbkdf(password(options), salt, 10000, "SHA256");
    Secret plain(crypto::open(crypto::base64(encoded.substr(0, first)), key->view(),
                              crypto::base64(encoded.substr(last + 1))));
    auto doc = json(plain.view());
    require(doc.getIf<JsonArray>() != nullptr, "Malformed 2FAS account array.");
    return doc;
}

ImportResult twofas(const JsonObject &o, const ImportOptions &options) {
    auto version = number(o, "schemaVersion", 0);
    require(version >= 1 && version <= 4, "Unsupported 2FAS schema version.");
    JsonValue decrypted;
    const auto *services = &field(o, "services");
    if (auto encoded = field(o, "servicesEncrypted").getIf<std::string>()) {
        decrypted = decryptTwofas(*encoded, options);
        services = &decrypted;
    }
    ImportResult r;
    r.source = "2FAS";
    for (const auto &v : array(*services)) {
        const auto &e = object(v);
        const auto &otp = object(field(e, "otp"));
        auto issuer = string(e, "name", string(otp, "issuer"));
        if (issuer.empty())
            issuer = string(otp, "issuer");
        auto type = string(otp, "tokenType", "TOTP");
        auto d = number(otp, "digits", defaultDigits(type)), p = number(otp, "period", 30);
        require(d <= 10 && p <= 86400, "OTP parameters exceed supported limits.");
        append(r, type, issuer, string(otp, "account"), string(e, "secret"), string(otp, "algorithm", "SHA1"),
               int(d), int(p));
    }
    return r;
}

ImportResult ente(const JsonObject &o, const ImportOptions &options) {
    require(number(o, "version", 0) == 1, "Unsupported Ente export version.");
    const auto &k = object(field(o, "kdfParams"));
    auto key =
        crypto::argon(password(options), crypto::base64(string(k, "salt")),
                      std::uint64_t(number(k, "opsLimit", 0)), std::uint64_t(number(k, "memLimit", 0)));
    auto plain = secret(crypto::enteOpen(crypto::base64(string(o, "encryptedData")), key->bytes(),
                                         crypto::base64(string(o, "encryptionNonce"))));
    auto r = text(plain->bytes());
    r.source = "Ente Auth";
    return r;
}

ImportResult proton(const JsonObject &o, const ImportOptions &options) {
    require(number(o, "version", -1) == 1, "Unsupported Proton export version.");
    JsonValue decrypted;
    const auto *root = &o;
    if (o.contains("salt")) {
        auto key = crypto::argon(password(options), crypto::base64(string(o, "salt")), 2, 19 * 1024 * 1024);
        auto content = crypto::base64(string(o, "content"));
        require(content.size() >= 28, "Truncated Proton export.");
        auto plain =
            secret(crypto::open(ByteView(content).subspan(12), key->view(), ByteView(content).first(12),
                                asBytes("proton.authenticator.export.v1")));
        decrypted = json(plain->view());
        root = &object(decrypted);
        require(number(*root, "version", -1) == 1, "Unsupported Proton content version.");
    }
    ImportResult r;
    r.source = "Proton Authenticator";
    for (const auto &v : array(field(*root, "entries"))) {
        const auto &content = object(field(object(v), "content"));
        uri(r, string(content, "uri"),
            field(content, "name").type() == JsonValue::Type::Null ? std::string{} : string(content, "name"));
    }
    return r;
}

static void bitwardenEntry(ImportResult &r, const JsonObject &e) {
    const auto &login = object(field(e, "login"));
    require(!login.contains("password") && !login.contains("uris"),
            "Password-manager vaults are outside this release. Use a Bitwarden Authenticator export.");
    auto value = string(login, "totp");
    require(!value.empty(), "Missing OTP in Bitwarden Authenticator export.");
    if (value.find("://") != value.npos)
        uri(r, value);
    else
        append(r, "totp", string(e, "name"), string(login, "username"), value, "SHA1", 6, 30);
}

ImportResult bitwarden(const JsonObject &o) {
    auto encrypted = field(o, "encrypted").getIf<bool>();
    require(encrypted && !*encrypted, "Encrypted Bitwarden vaults are outside this release.");
    ImportResult r;
    r.source = "Bitwarden Authenticator";
    for (const auto &v : array(field(o, "items")))
        bitwardenEntry(r, object(v));
    return r;
}

static void record(ImportResult &r, const JsonObject &e, bool raivo) {
    auto issuer = string(e, "issuer"), account = string(e, raivo ? "account" : "label");
    const auto separator = account.find(" - ");
    if (!raivo && !e.contains("issuer") && separator != account.npos) {
        issuer = account.substr(0, separator);
        account.erase(0, separator + 3);
    }
    auto type = string(e, raivo ? "kind" : "type");
    auto d = number(e, "digits", defaultDigits(type)), p = number(e, raivo ? "timer" : "period", 30);
    require(d <= 10 && p <= 86400, "OTP parameters exceed supported limits.");
    append(r, type, issuer, account, string(e, "secret"), string(e, "algorithm", "SHA1"), int(d), int(p));
}

ImportResult records(const JsonArray &a) {
    require(!a.empty(), "The export contains no accounts.");
    bool raivo = object(a.front()).contains("kind");
    ImportResult r;
    r.source = raivo ? "Raivo OTP" : "andOTP";
    for (const auto &v : a)
        record(r, object(v), raivo);
    return r;
}

ImportResult jsonImport(const JsonValue &doc, const ImportOptions &options) {
    if (doc.getIf<JsonArray>())
        return records(array(doc));
    const auto &o = object(doc);
    if (o.contains("db"))
        return aegis(o, options);
    if (o.contains("schemaVersion"))
        return twofas(o, options);
    if (o.contains("kdfParams"))
        return ente(o, options);
    if (o.contains("entries") || o.contains("salt"))
        return proton(o, options);
    if (o.contains("items"))
        return bitwarden(o);
    throw Error("Unrecognized JSON export format.");
}
} // namespace aeris::imports
