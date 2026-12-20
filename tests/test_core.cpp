#include "check.h"
#include "core/error.h"
#include "core/otp.h"
#include "core/paths.h"
#include "core/utf8.h"
#include <array>
#include <cstdlib>
#include <filesystem>
#include <sodium.h>

using namespace aeris;
namespace fs = std::filesystem;
constexpr std::string_view otpKey = "12345678901234567890";

AERIS_TEST(rfc) {
    constexpr std::int64_t times[] = {59, 1111111109, 1111111111, 1234567890, 2000000000, 20000000000LL};
    constexpr const char *algorithms[] = {"SHA1", "SHA256", "SHA512"};
    constexpr std::string_view keys[] = {otpKey, "12345678901234567890123456789012",
                                         "1234567890123456789012345678901234567890123456789012345678901234"};
    constexpr const char *expected[][3] = {
        {"94287082", "46119246", "90693936"}, {"07081804", "68084774", "25091201"},
        {"14050471", "67062674", "99943326"}, {"89005924", "91819424", "93441116"},
        {"69279037", "90698825", "38618901"}, {"65353130", "77737706", "47863826"}};
    for (std::size_t a = 0; a < std::size(algorithms); ++a) {
        Entry e("", "", toBytes(keys[a]), algorithms[a], 8);
        for (std::size_t t = 0; t < std::size(times); ++t)
            AERIS_EQ(OtpEngine::at(e, times[t]).text, expected[t][a]);
    }
}

AERIS_TEST(rollover) {
    std::int64_t now = 59;
    OtpEngine engine([&now] { return now; });
    Entry e("", "", toBytes(otpKey));
    auto before = engine.current(e);
    AERIS_EQ(before.remaining, 1);
    now = 60;
    auto after = engine.current(e);
    AERIS_EQ(after.remaining, 30);
    AERIS_CHECK(before.text != after.text);
    now = 29;
    AERIS_EQ(engine.current(e).remaining, 1);
    now = 59;
    AERIS_EQ(engine.current(e).text, before.text);
    Entry custom("", "", toBytes(otpKey), "SHA1", 8, 45);
    AERIS_EQ(OtpEngine::at(custom, 89).remaining, 1);
    AERIS_EQ(OtpEngine::at(custom, 90).remaining, 45);
    AERIS_THROWS(OtpEngine::at(e, -1), Error);
    AERIS_EQ(OtpEngine().current(e).text.size(), 6u);
}

AERIS_TEST(steam) {
    Entry e("Steam", "synthetic", toBytes(otpKey), "SHA1", 5, 30, TokenType::Steam);
    AERIS_EQ(OtpEngine::at(e, 0).text, "GG5F5");
    AERIS_EQ(OtpEngine::at(e, 59).text, "PV9M4");
    AERIS_EQ(OtpEngine::at(e, 1111111109).text, "PY4YB");
    AERIS_THROWS(Entry("", "", Bytes{1}, "SHA256", 5, 30, TokenType::Steam), Error);
    AERIS_THROWS(Entry("", "", Bytes{1}, "SHA1", 6, 30, TokenType::Steam), Error);
}

AERIS_TEST(entryBounds) {
    const auto label = std::string(1022, 'x') + "🌕";
    Entry e(label, label, Bytes(1024), "SHA512", 10, 86400);
    AERIS_EQ(OtpEngine::at(e, 0).text.size(), 10u);
    AERIS_THROWS(Entry(label + "x", "", Bytes{1}), Error);
    AERIS_THROWS(Entry("", label + "x", Bytes{1}), Error);
    AERIS_THROWS(Entry("\xff", "", Bytes{1}), Error);
    AERIS_THROWS(Entry("", "\xc0\x80", Bytes{1}), Error);
    AERIS_THROWS(Entry("", "", {}), Error);
    AERIS_THROWS(Entry("", "", Bytes(1025)), Error);
    AERIS_THROWS(Entry("", "", Bytes{1}, "MD5"), Error);
    AERIS_THROWS(Entry("", "", Bytes{1}, "SHA1", 0), Error);
    AERIS_THROWS(Entry("", "", Bytes{1}, "SHA1", 11), Error);
    AERIS_THROWS(Entry("", "", Bytes{1}, "SHA1", 6, 0), Error);
    AERIS_THROWS(Entry("", "", Bytes{1}, "SHA1", 6, 86401), Error);
}

AERIS_TEST(cryptoRoundtrip) {
    auto k = crypto::random(32), n = crypto::random(12);
    const auto plain = toBytes("synthetic secret");
    const auto aad = asBytes("context");
    auto cipher = crypto::seal(plain, k, n, aad);
    AERIS_EQ(crypto::open(cipher, k, n, aad), plain);
    AERIS_THROWS(crypto::open(cipher, k, n, asBytes("other context")), Error);
    cipher[0] ^= 1;
    AERIS_THROWS(crypto::open(cipher, k, n, aad), Error);
    AERIS_THROWS(crypto::open(Bytes(15), k, n), Error);
    const auto tag = crypto::seal({}, Bytes(32), Bytes(12));
    AERIS_EQ(crypto::toHex(tag), "530f8afbc74536b9a963b4f1c4cb738b");
    AERIS_CHECK(crypto::open(tag, Bytes(32), Bytes(12)).empty());
}

AERIS_TEST(enteStream) {
    AERIS_CHECK(sodium_init() >= 0);
    const auto key = crypto::random(32);
    Bytes header(crypto_secretstream_xchacha20poly1305_HEADERBYTES);
    const auto plain = asBytes("synthetic secret");
    Bytes cipher(plain.size() + crypto_secretstream_xchacha20poly1305_ABYTES);
    crypto_secretstream_xchacha20poly1305_state state;
    AERIS_EQ(crypto_secretstream_xchacha20poly1305_init_push(&state, header.data(), key.data()), 0);
    AERIS_EQ(crypto_secretstream_xchacha20poly1305_push(&state, cipher.data(), nullptr, plain.data(),
                                                        plain.size(), nullptr, 0,
                                                        crypto_secretstream_xchacha20poly1305_TAG_FINAL),
             0);
    sodium_memzero(&state, sizeof state);
    AERIS_EQ(crypto::enteOpen(cipher, key, header), toBytes("synthetic secret"));
    cipher.back() ^= 1;
    AERIS_THROWS(crypto::enteOpen(cipher, key, header), Error);
}

AERIS_TEST(strictDecoding) {
    AERIS_EQ(crypto::base32("MZXW6==="), toBytes("foo"));
    AERIS_EQ(crypto::base32("mZ-x w6"), toBytes("foo"));
    AERIS_EQ(crypto::base32("MY======"), toBytes("f"));
    AERIS_EQ(crypto::base32("MZXQ"), toBytes("fo"));
    AERIS_EQ(crypto::base32("MZXW6YQ="), toBytes("foob"));
    AERIS_EQ(crypto::base32("MZXW6YTB"), toBytes("fooba"));
    AERIS_EQ(crypto::base32(std::string(2048, 'A')).size(), 1280u);
    AERIS_THROWS(crypto::base32(std::string(2050, 'A')), Error);
    for (const auto *bad : {"", " -", "MZXW7===", "!secret", "M", "AAA", "AAAAAA",
                            "MY=", "MY=Y====", "MY==============", "MY\n", "MZ"})
        AERIS_THROWS(crypto::base32(bad), Error);
}

AERIS_TEST(base64) {
    const Bytes binary{0, 0xff, 0xfe, 0xfb};
    AERIS_EQ(crypto::toBase64(binary), "AP/++w==");
    AERIS_EQ(crypto::base64("AP/++w=="), binary);
    AERIS_EQ(crypto::base64("Zm8="), toBytes("fo"));
    AERIS_EQ(crypto::toBase64(asBytes("foo")), "Zm9v");
    AERIS_CHECK(crypto::base64("").empty());
    AERIS_CHECK(crypto::toBase64({}).empty());
    for (const auto *bad : {"@abc", "Zg", "Zg=", "Zg===", "====", "Z=g=", "Zh==", "Zm9=", "Z g=", "AA-_"})
        AERIS_THROWS(crypto::base64(bad), Error);
    AERIS_THROWS(crypto::base64(std::string_view("AAA\0", 4)), Error);
}

AERIS_TEST(hex) {
    const Bytes bytes{0, 0x1a, 0xbc, 0xff};
    AERIS_EQ(crypto::toHex(bytes), "001abcff");
    AERIS_EQ(crypto::hex("001AbCfF"), bytes);
    AERIS_CHECK(crypto::hex("").empty());
    AERIS_CHECK(crypto::toHex({}).empty());
    for (const auto *bad : {"abc", "ab0z", "0x00", "aa 0", "0\n"})
        AERIS_THROWS(crypto::hex(bad), Error);
}

AERIS_TEST(kdfBounds) {
    const auto pw = asBytes("pw");
    AERIS_THROWS(crypto::argon(pw, Bytes(16, 's'), 100, 8192), Error);
    AERIS_THROWS(crypto::argon(pw, Bytes(16, 's'), 2, 1073741825), Error);
    AERIS_THROWS(crypto::argon(pw, Bytes(16, 's'), 5, 1073741824), Error);
    AERIS_THROWS(crypto::scrypt(pw, asBytes("12345678"), 1ULL << 40, 8, 1), Error);
    AERIS_THROWS(crypto::scrypt(pw, asBytes("12345678"), 3, 8, 1), Error);
    AERIS_THROWS(crypto::pbkdf(pw, asBytes("salt"), 10000001, "SHA1"), Error);
    AERIS_THROWS(crypto::pbkdf(pw, {}, 1, "SHA1"), Error);
}

AERIS_TEST(keyDerivation) {
    AERIS_CHECK(sodium_init() >= 0);
    const auto password = secretFromString("password");
    const auto key = crypto::pbkdf(password->view(), asBytes("salt"), 1, "SHA256");
    AERIS_EQ(crypto::toHex(key->view()), "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
    AERIS_EQ(crypto::scrypt(password->view(), asBytes("12345678"), 16, 1, 1)->view().size(), 32u);
    AERIS_EQ(crypto::argon(password->view(), Bytes(16), 1, 8192)->view().size(), 32u);
    AERIS_EQ(crypto::toHex(crypto::hash(asBytes("abc"))),
             "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

AERIS_TEST(utf8Validation) {
    constexpr char32_t points[] = {0, 0x7f, 0x80, 0x7ff, 0x800, 0xd7ff, 0xe000, 0xffff, 0x10000, 0x10ffff};
    std::string text;
    for (auto cp : points)
        utf8::appendCodePoint(text, cp);
    AERIS_CHECK(utf8::isValid(text));
    AERIS_CHECK(utf8::isValid(asBytes(text)));
    AERIS_EQ(utf8::utf16Length(text), 12u);
    AERIS_EQ(utf8::utf16Length("a€🌕"), 4u);
    std::size_t offset = 0;
    char32_t cp = 0;
    for (auto expected : points) {
        AERIS_CHECK(utf8::nextCodePoint(text, offset, cp));
        AERIS_EQ(cp, expected);
    }
    AERIS_CHECK(!utf8::nextCodePoint(text, offset, cp));
    AERIS_THROWS(utf8::appendCodePoint(text, 0xd800), Error);
    AERIS_THROWS(utf8::appendCodePoint(text, 0x110000), Error);
}

AERIS_TEST(malformedUtf8) {
    for (const auto *bad : {"\x80", "\xc0\x80", "\xe0\x9f\xbf", "\xf0\x8f\xbf\xbf", "\xed\xa0\x80",
                            "\xed\xbf\xbf", "\xf4\x90\x80\x80", "\xf8\x88\x80\x80\x80", "\xff", "\xc2",
                            "\xe2\x82", "\xf0\x90\x80", "\xe2!\x80", "x\xc2!"}) {
        AERIS_CHECK(!utf8::isValid(bad));
        AERIS_CHECK(!utf8::isValid(asBytes(bad)));
        AERIS_THROWS(utf8::utf16Length(bad), Error);
    }
}

AERIS_TEST(textHelpers) {
    AERIS_EQ(utf8::stripBom("\xef\xbb\xbf\xef\xbb\xbf!"), "\xef\xbb\xbf!");
    AERIS_EQ(utf8::trimAscii(" \t\nX Y\v\f\r"), "X Y");
    AERIS_EQ(utf8::toLowerAscii("ABCÉ"), "abcÉ");
    AERIS_EQ(utf8::toUpperAscii("abcé"), "ABCé");
    AERIS_CHECK(utf8::equalsIgnoreCaseAscii("sHa1", "SHA1"));
    AERIS_CHECK(!utf8::equalsIgnoreCaseAscii("é", "É"));
    AERIS_EQ(utf8::caseFold("ÀÉØ ſK Σς ΟΔΟΣ ЁЖ"), "àéø sk σσ οδοσ ёж");
    AERIS_CHECK(utf8::containsIgnoreCase("MÜNCHEN", "ünch"));
    AERIS_CHECK(!utf8::containsIgnoreCase("abc", "abcd"));
    for (char32_t cp :
         std::u32string_view(U" \t\n\r\v\f\u0085\u00a0\u1680\u2000\u200a\u2028\u2029\u202f\u205f\u3000"))
        AERIS_CHECK(utf8::isUnicodeWhitespace(cp));
    AERIS_CHECK(!utf8::isUnicodeWhitespace(0x200b));
    AERIS_CHECK(!utf8::isUnicodeWhitespace(0xfeff));
}

AERIS_TEST(paths) {
    const auto exe = paths::executableDir();
    AERIS_CHECK(exe.is_absolute());
    AERIS_CHECK(fs::is_directory(exe));
    AERIS_EQ(paths::appDataDir().filename(), "aeris");
    AERIS_EQ(paths::appDataDir().parent_path().filename(), "CYBER FRACTURE");
    const auto pak = paths::findBrandsPak(exe);
    AERIS_CHECK(pak.empty() || fs::is_regular_file(pak));
}

#ifndef _WIN32
namespace {
class ScopedEnvironment {
  public:
    explicit ScopedEnvironment(const char *name) : name_(name) {
        if (const auto *value = std::getenv(name)) {
            previous_ = value;
            present_ = true;
        }
    }
    ~ScopedEnvironment() {
        if (present_)
            setenv(name_, previous_.c_str(), 1);
        else
            unsetenv(name_);
    }
    void set(const fs::path &path) const {
        AERIS_EQ(setenv(name_, path.c_str(), 1), 0);
    }

  private:
    const char *name_;
    std::string previous_;
    bool present_ = false;
};
} // namespace

AERIS_TEST(pathOverrides) {
    const auto root = paths::executableDir();
    ScopedEnvironment pak("AERIS_BRANDS_PAK");
    const auto file = fs::absolute(__FILE__);
    pak.set(file);
    AERIS_EQ(paths::findBrandsPak(root), file);
    ScopedEnvironment home("HOME");
    home.set(root);
#ifdef __APPLE__
    AERIS_EQ(paths::appDataDir(), root / "Library/Application Support/CYBER FRACTURE/aeris");
#else
    ScopedEnvironment data("XDG_DATA_HOME"), config("XDG_CONFIG_HOME");
    data.set(root / "data");
    config.set(root / "config");
    AERIS_EQ(paths::appDataDir(), root / "data/CYBER FRACTURE/aeris");
    AERIS_EQ(paths::configFilePath(), root / "config/CYBER FRACTURE/aeris.conf");
    data.set({});
    config.set({});
    AERIS_EQ(paths::appDataDir(), root / ".local/share/CYBER FRACTURE/aeris");
    AERIS_EQ(paths::configFilePath(), root / ".config/CYBER FRACTURE/aeris.conf");
    data.set("relative/data");
    config.set("relative/config");
    AERIS_EQ(paths::appDataDir(), root / ".local/share/CYBER FRACTURE/aeris");
    AERIS_EQ(paths::configFilePath(), root / ".config/CYBER FRACTURE/aeris.conf");
#endif
}
#endif

AERIS_MAIN()
