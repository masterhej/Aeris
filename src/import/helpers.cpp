#include <nuski/core/json.h>

// Provide the names expected by helpers.h for Nuski versions with nested JSON types.
namespace nuski::core {
using JsonObject = JsonValue::Object;
using JsonArray = JsonValue::Array;
} // namespace nuski::core

#include "core/utf8.h"
#include "helpers.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <nuski/core/url.h>
#include <ranges>

namespace aeris::imports {
using nuski::core::Url;

int defaultDigits(std::string_view type) {
    return utf8::equalsIgnoreCaseAscii(type, "steam") ? 5 : 6;
}

std::string string(const JsonObject &o, std::string_view field, std::string fallback) {
    auto it = o.find(std::string(field));
    if (it == o.end())
        return fallback;
    auto value = it->second.getIf<std::string>();
    require(value != nullptr, "Malformed text field in export.");
    return *value;
}

static std::int64_t checkedNumber(const JsonValue &value) {
    constexpr std::int64_t limit = 1099511627776LL;
    constexpr auto error = "Numeric field exceeds supported limits.";
    if (auto integer = value.getIf<std::int64_t>()) {
        require(*integer >= 0 && *integer <= limit, error);
        return *integer;
    }
    if (auto real = value.getIf<double>()) {
        require(std::isfinite(*real) && *real >= 0 && *real <= limit && std::floor(*real) == *real, error);
        return static_cast<std::int64_t>(*real);
    }
    auto text = value.getIf<std::string>();
    require(text != nullptr, "Malformed numeric field.");
    std::uint64_t n = 0;
    const auto end = text->data() + text->size();
    auto [ptr, ec] = std::from_chars(text->data(), end, n, 10);
    require(ec == std::errc{} && ptr == end && n <= limit, error);
    return static_cast<std::int64_t>(n);
}

std::int64_t number(const JsonObject &o, std::string_view field, std::int64_t fallback) {
    auto it = o.find(std::string(field));
    return it == o.end() ? fallback : checkedNumber(it->second);
}

const JsonObject &object(const JsonValue &v) {
    auto o = v.getIf<JsonObject>();
    require(o != nullptr, "Expected an object in export.");
    return *o;
}

const JsonArray &array(const JsonValue &v) {
    auto a = v.getIf<JsonArray>();
    require(a != nullptr, "Expected an account array in export.");
    require(a->size() <= Importer::MaxEntries, "Too many accounts.");
    return *a;
}

JsonValue json(ByteView data, std::size_t limit) {
    require(data.size() <= limit, "JSON data exceeds the supported size.");
    require(utf8::isValid(data), "Export is not valid UTF-8.");
    auto doc = JsonValue::parse(utf8::stripBom(asStringView(data)));
    require(doc && (doc->getIf<JsonObject>() || doc->getIf<JsonArray>()), "Malformed JSON export.");
    return std::move(*doc);
}

const Bytes &password(const ImportOptions &options) {
    if (!options.password)
        throw Error("Enter the export password.", ErrorKind::PasswordRequired);
    require(options.password->bytes().size() <= 4096, "Password exceeds supported length.");
    return options.password->bytes();
}

void append(ImportResult &r, std::string type, std::string issuer, std::string account,
            std::string_view encoded, std::string algorithm, int digits, int period) {
    require(r.entries.size() + r.unsupported.size() < Importer::MaxEntries, "Too many accounts.");
    require(utf8::utf16Length(issuer) <= 1024 && utf8::utf16Length(account) <= 1024 &&
                utf8::utf16Length(type) <= 40,
            "Account metadata exceeds supported length.");
    type = utf8::toLowerAscii(type);
    if (type != "totp" && type != "steam") {
        r.unsupported.push_back({issuer + " / " + account, type == "hotp"
                                                               ? "HOTP (counter-based)"
                                                               : "Unsupported token type: " + type});
        return;
    }
    algorithm = utf8::toUpperAscii(algorithm);
    std::erase(algorithm, '-');
    r.entries.push_back(std::make_shared<Entry>(std::move(issuer), std::move(account),
                                                crypto::base32(encoded), std::move(algorithm), digits, period,
                                                type == "steam" ? TokenType::Steam : TokenType::Totp));
}

static JsonObject query(Url &url) {
    // Form encoding applies only to OTP queries. Leave escaped %2B and path '+' intact.
    if (url.query)
        std::ranges::replace(*url.query, '+', ' ');
    JsonObject fields;
    for (auto &param : url.queryParams()) {
        auto value = std::move(param.value).value_or("");
        require(utf8::isValid(param.key) && utf8::isValid(value), "Malformed OTP link.");
        require(fields.emplace(std::move(param.key), std::move(value)).second,
                "Duplicate parameter in OTP link.");
    }
    return fields;
}

static std::string decoded(std::string_view component) {
    auto value = Url::percentDecode(component);
    require(value && utf8::isValid(*value), "Malformed OTP link.");
    return std::move(*value);
}

static void otpLink(ImportResult &r, std::string type, std::string label, const JsonObject &o,
                    std::string_view name) {
    auto issuer = string(o, "issuer");
    const auto colon = label.find(':');
    if (colon != label.npos) {
        auto prefix = label.substr(0, colon);
        require(issuer.empty() || issuer == prefix, "Conflicting issuers in OTP link.");
        issuer = std::move(prefix);
        label.erase(0, colon + 1);
    }
    if (!name.empty())
        label = name;
    if (string(o, "encoder") == "steam")
        type = "steam";
    const auto d = number(o, "digits", defaultDigits(type));
    const auto p = number(o, "period", 30);
    require(d <= 10 && p <= 86400, "OTP parameters exceed supported limits.");
    append(r, type, issuer, label, string(o, "secret"), string(o, "algorithm", "SHA1"), int(d), int(p));
}

void uri(ImportResult &r, std::string_view text, std::string_view name) {
    require(utf8::utf16Length(text) <= 8192, "OTP link exceeds supported size.");
    // Nuski parses ASCII URIs. Escape only non-ASCII bytes of a UTF-8 label or query.
    std::string ascii;
    for (unsigned char c : text) {
        if (c < 128)
            ascii += static_cast<char>(c);
        else
            ascii += Url::percentEncode(std::string_view(reinterpret_cast<const char *>(&c), 1));
    }
    auto url = Url::parse(ascii);
    require(url && url->hasAuthority && !url->fragment && !url->userinfo, "Malformed OTP link.");
    auto host = decoded(url->host);
    auto fields = query(*url);
    if (utf8::equalsIgnoreCaseAscii(url->scheme, "steam")) {
        append(r, "steam", "Steam", std::string(name), host, "SHA1", 5, 30);
        return;
    }
    require(utf8::equalsIgnoreCaseAscii(url->scheme, "otpauth"), "Unsupported link in export.");
    std::string_view path = url->path;
    if (path.starts_with('/'))
        path.remove_prefix(1);
    otpLink(r, std::move(host), decoded(path), fields, name);
}

ImportResult text(ByteView data) {
    require(utf8::isValid(data), "Export is not valid UTF-8.");
    ImportResult r;
    r.source = "OTP links / Ente Auth";
    auto decodedText = utf8::stripBom(asStringView(data));
    for (auto line : decodedText | std::views::split('\n')) {
        auto s = utf8::trimAscii(std::string_view(line.begin(), line.end()));
        if (!s.empty())
            uri(r, s);
    }
    return r;
}
} // namespace aeris::imports
