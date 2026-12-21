#include "check.h"
#include "core/otp.h"
#include "import/helpers.h"
#include "import/migration.h"
#include <fstream>
#include <iterator>
#include <limits>
#include <nuski/core/url.h>

using namespace aeris;
using imports::JsonArray;
using imports::JsonObject;
using imports::JsonValue;

static Bytes readFixture(const std::string &name) {
    std::ifstream input(std::filesystem::path(FIXTURE_DIR) / name, std::ios::binary);
    if (!input)
        AERIS_FAIL("Missing synthetic fixture " + name);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

static ImportResult parseOne(Bytes data, const ImportOptions &options = {}) {
    const ImportFile files[]{{std::move(data), false}};
    return Importer::parse(files, options);
}

static ImportOptions optionsFor(const JsonObject &spec) {
    ImportOptions options;
    auto password = spec.find("password");
    if (password != spec.end()) {
        if (password->second == JsonValue(true))
            options.password = secretFromString("synthetic päss🔐");
        if (password->second.getIf<std::string>())
            options.password = secretFromString("wrong password");
    }
    auto hint = imports::string(spec, "hint");
    if (hint == "current")
        options.hint = FormatHint::AndOtpCurrent;
    if (hint == "legacy")
        options.hint = FormatHint::AndOtpLegacy;
    return options;
}

static void fixture(const JsonObject &spec) {
    std::vector<ImportFile> files;
    for (const auto &name : imports::array(spec.at("files"))) {
        auto path = name.getIf<std::string>();
        AERIS_CHECK(path);
        files.push_back({readFixture(*path), false});
    }
    auto options = optionsFor(spec);
    if (spec.contains("fail") && spec.at("fail") == JsonValue(true)) {
        AERIS_THROWS(Importer::parse(files, options), Error);
        return;
    }
    auto result = Importer::parse(files, options);
    AERIS_EQ(result.entries.size(), static_cast<std::size_t>(imports::number(spec, "count", 1)));
    AERIS_EQ(result.unsupported.size(), static_cast<std::size_t>(imports::number(spec, "unsupported", 0)));
    AERIS_CHECK(!result.source.empty());
    AERIS_CHECK(!result.entries.empty());
    AERIS_CHECK(!OtpEngine::at(*result.entries.front(), 59).text.empty());
    AERIS_EQ(result.entries.front()->key->bytes(), toBytes("12345678901234567890"));
}

static void registerFixtures() {
    const auto manifest = imports::json(readFixture("manifest.json"));
    AERIS_CHECK(!imports::array(manifest).empty());
    for (const auto &item : imports::array(manifest)) {
        const auto &spec = imports::object(item);
        auto name = "fixtures/" + imports::string(spec, "name");
        test::registry().push_back({name, [spec] { fixture(spec); }});
    }
}

AERIS_TEST(limits) {
    AERIS_THROWS(parseOne(Bytes(Importer::MaxFile + 1, 'x')), Error);
    AERIS_THROWS(Importer::parse(std::vector<ImportFile>(101)), Error);
    auto doc = imports::json(readFixture("ente-encrypted.json"));
    auto root = doc.getIf<JsonObject>();
    AERIS_CHECK(root);
    auto params = root->at("kdfParams").getIf<JsonObject>();
    AERIS_CHECK(params);
    params->at("memLimit") = 2147483648.0;
    ImportOptions options;
    options.password = secretFromString("pw");
    AERIS_THROWS(parseOne(toBytes(doc.serialize()), options), Error);
}

AERIS_TEST(passwordAndFormat) {
    try {
        parseOne(readFixture("aegis-encrypted.json"));
        AERIS_FAIL("Expected password prompt");
    } catch (const Error &e) {
        AERIS_EQ(e.kind(), ErrorKind::PasswordRequired);
    }
    try {
        parseOne(readFixture("andotp-current.bin"));
        AERIS_FAIL("Expected format prompt");
    } catch (const Error &e) {
        AERIS_EQ(e.kind(), ErrorKind::Ambiguous);
    }
}

AERIS_TEST(numericBounds) {
    const std::string prefix = "otpauth://totp/test?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ&";
    for (const auto &parameter : {"digits=-4294967290", "period=-4294967266", "period=1099511627777"})
        AERIS_THROWS(parseOne(toBytes(prefix + parameter)), Error);
}

AERIS_TEST(numericTypes) {
    for (const auto &value : JsonArray{1099511627776LL, 1099511627776.0, "1099511627776"})
        AERIS_EQ(imports::number({{"n", value}}, "n", -1), 1099511627776LL);
    for (const auto &value : JsonArray{true, nullptr, -1, 1.5, 1099511627777LL, "12x", "+1", "-0", " 1", "",
                                       std::numeric_limits<double>::infinity()})
        AERIS_THROWS(imports::number({{"n", value}}, "n", -1), Error);
}

AERIS_TEST(sourceUntouched) {
    const auto path = std::filesystem::path(FIXTURE_DIR) / "links.txt";
    const auto bytes = readFixture("links.txt");
    AERIS_EQ(Importer::read({path}).entries.size(), 1u);
    const auto utf8Path = path.u8string();
    AERIS_EQ(Importer::readPaths({std::string(utf8Path.begin(), utf8Path.end())}).entries.size(), 1u);
    AERIS_EQ(readFixture("links.txt"), bytes);
}

AERIS_TEST(otpLinks) {
    auto result = parseOne(toBytes("otpauth://totp/A+B:alice?issuer=A%2BB&secret=MY"));
    AERIS_EQ(result.entries.front()->issuer, "A+B");
    const auto spaced = parseOne(toBytes("otpauth://totp/alice?issuer=A+B%2BC&secret=MY"));
    AERIS_EQ(spaced.entries.front()->issuer, "A B+C");
    auto steam = parseOne(toBytes("steam://GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"));
    AERIS_EQ(steam.entries.front()->type, TokenType::Steam);
    for (auto link : {"otpauth://totp/test?secret=MY#", "otpauth://user@totp/test?secret=MY",
                      "otpauth://totp/test?secret=MY&%73ecret=MY", "otpauth://totp/%FF?secret=MY",
                      "otpauth://totp/test?secret=MY&issuer=%C3"})
        AERIS_THROWS(parseOne(toBytes(link)), Error);
}

AERIS_TEST(unsupportedMigrationImage) {
    const ImportFile files[]{{toBytes("GIF89a"), true}};
    try {
        Importer::parse(files);
        AERIS_FAIL("Expected unsupported screenshot format");
    } catch (const Error &e) {
        AERIS_EQ(e.kind(), ErrorKind::Invalid);
        AERIS_EQ(e.message(), "Only PNG/JPEG migration screenshots are supported.");
    }
}

static void expectImageRejection(Bytes header) {
    try {
        parseOne(std::move(header));
        AERIS_FAIL("Expected oversized screenshot rejection");
    } catch (const Error &e) {
        AERIS_EQ(e.kind(), ErrorKind::Invalid);
        AERIS_EQ(e.message(), "Unable to decode image.");
    }
}

AERIS_TEST(oversizedJpeg) {
    // SOI and a grayscale SOF0 frame declaring 4097 x 4097 pixels.
    expectImageRejection(crypto::hex("ffd8ffc0000b081001100101011100"));
}

AERIS_TEST(oversizedPng) {
    // PNG signature and a complete 5001 x 5001 RGBA IHDR, including its CRC.
    expectImageRejection(crypto::hex("89504e470d0a1a0a0000000d49484452"
                                     "0000138900001389080600000079063f50"));
}

static std::string wireVarint(std::uint64_t value) {
    std::string out;
    while (value > 0x7fULL) {
        out.push_back(char((value & 0x7fULL) | 0x80ULL));
        value >>= 7;
    }
    out.push_back(char(value));
    return out;
}

static std::string wireInt(std::uint32_t field, std::uint64_t value) {
    return wireVarint(std::uint64_t(field) << 3) + wireVarint(value);
}

static std::string wireBytes(std::uint32_t field, std::string_view data) {
    return wireVarint((std::uint64_t(field) << 3) | 2ULL) + wireVarint(std::uint64_t(data.size())) +
           std::string(data);
}

static std::string wireUnknownFields() {
    return wireInt(99, 123456789ULL) + wireVarint((100ULL << 3) | 1ULL) + std::string(8, '\x11') +
           wireBytes(101, "future") + wireVarint((102ULL << 3) | 5ULL) + std::string(4, '\x22');
}

static std::string migrationLink(const std::string &payload) {
    return "otpauth-migration://offline?data=" +
           nuski::core::Url::percentEncode(crypto::toBase64(asBytes(payload)));
}

AERIS_TEST(migrationLiteralPlus) {
    const std::string rawSecret(6, '\xfb');
    const auto account = wireBytes(1, rawSecret) + wireInt(4, 1) + wireInt(5, 1) + wireInt(6, 2);
    const auto batch = wireBytes(1, account) + wireInt(2, 1) + wireInt(3, 1);
    const auto payload = crypto::toBase64(asBytes(batch));
    AERIS_CHECK(payload.find('+') != payload.npos);
    const auto link = "otpauth-migration://offline?data=" + payload;
    const auto result = parseOne(toBytes(link));
    AERIS_EQ(result.entries.front()->key->bytes(), toBytes(rawSecret));
    const auto mixed = parseOne(toBytes("OtpAuth-Migration://Offline?data=" + payload));
    AERIS_EQ(mixed.entries.front()->key->bytes(), toBytes(rawSecret));
    AERIS_THROWS(parseOne(toBytes(link + "&data=" + payload)), Error);
}

AERIS_TEST(migrationWireLeadingBom) {
    const std::string name = "\uFEFFalice";
    const std::string issuer = "\uFEFFCorp";
    const auto account = wireBytes(2, name) + wireBytes(3, issuer);
    const auto batch = imports::parseMigrationBatch(asBytes(wireBytes(1, account)));
    AERIS_EQ(batch.accounts.size(), 1u);
    AERIS_EQ(batch.accounts.front().name, name);
    AERIS_EQ(batch.accounts.front().issuer, issuer);
}

AERIS_TEST(migrationWireValid) {
    const std::string rawSecret("\x00\x80\xff\x12\x34\x56\x78\x90\xab\xcd", 10);
    const std::string totp = wireBytes(1, rawSecret) + wireBytes(2, "Étoile:alice@example.test") +
                             wireBytes(3, "Étoile") + wireInt(4, 1) + wireInt(4, 2) + wireInt(5, 2) +
                             wireInt(6, 2) + wireUnknownFields();
    const std::string hotp = wireBytes(1, "1234567890") + wireBytes(2, "bob") + wireBytes(3, "Corp") +
                             wireInt(4, 3) + wireInt(5, 1) + wireInt(6, 1) + wireInt(7, 42);
    const std::int32_t negId = -123456789;
    const std::uint64_t negIdWire = static_cast<std::uint64_t>(static_cast<std::int64_t>(negId));
    const std::string part0 = wireBytes(1, totp) + wireBytes(1, hotp) + wireInt(2, 1) + wireInt(3, 2) +
                              wireInt(4, 0) + wireInt(5, negIdWire) + wireUnknownFields();
    const std::string part1 =
        wireBytes(1, totp) + wireInt(2, 1) + wireInt(3, 2) + wireInt(4, 1) + wireInt(5, negIdWire);

    const auto decoded = imports::parseMigrationBatch(asBytes(part0));
    AERIS_EQ(decoded.version, 1);
    AERIS_EQ(decoded.size, 2);
    AERIS_EQ(decoded.index, 0);
    AERIS_EQ(decoded.id, negId);
    AERIS_EQ(decoded.accounts.size(), 2u);
    AERIS_EQ(decoded.accounts[0].secret, toBytes(rawSecret));
    AERIS_EQ(decoded.accounts[0].name, "Étoile:alice@example.test");
    AERIS_EQ(decoded.accounts[0].issuer, "Étoile");
    AERIS_EQ(decoded.accounts[0].algorithm, 2);
    AERIS_EQ(decoded.accounts[0].digits, 2);
    AERIS_EQ(decoded.accounts[0].type, 2);
    AERIS_EQ(decoded.accounts[1].type, 1);
    AERIS_EQ(decoded.accounts[1].counter, 42);

    const auto imported = parseOne(toBytes(migrationLink(part1) + "\n" + migrationLink(part0)));
    AERIS_EQ(imported.entries.size(), 2u);
    AERIS_EQ(imported.unsupported.size(), 1u);
    AERIS_EQ(imported.entries.front()->account, "alice@example.test");
    AERIS_EQ(imported.entries.front()->algorithm, "SHA256");
    AERIS_EQ(imported.entries.front()->digits, 8);
    AERIS_EQ(imported.entries.front()->key->bytes(), toBytes(rawSecret));
}

AERIS_TEST(migrationWireMalformed) {
    const std::string invalidUtf8("\xff\xfe", 2);
    const std::string truncatedUtf8("\xc3", 1);
    const std::string overlongVarint =
        wireVarint(2ULL << 3) + std::string(10, '\x80') + std::string(1, '\x00');
    const std::string hugeLength = wireVarint((1ULL << 3) | 2ULL) + wireVarint(0xffffffffULL) + "ab";
    std::string tooManyAccounts;
    tooManyAccounts.reserve((Importer::MaxEntries + 1) * 2);
    for (std::size_t i = 0; i <= Importer::MaxEntries; ++i)
        tooManyAccounts.append("\x0a\x00", 2);

    const std::vector<std::string> malformed{
        std::string("\x80", 1),                                                  // truncated varint tag
        wireVarint(2ULL << 3) + std::string(9, '\x80'),                          // truncated varint value
        overlongVarint,                                                          // >10-byte varint
        wireVarint(2ULL << 3) + std::string(9, '\xff') + std::string(1, '\x02'), // 10th byte > 1 overflow
        wireVarint(0x100000008ULL) + wireVarint(1),                              // tag > uint32_t max
        wireVarint((1ULL << 3) | 2ULL) + wireVarint(5) + "ab",                   // truncated length-delimited
        hugeLength,                                                              // huge length overflow guard
        wireVarint((10ULL << 3) | 5ULL) + std::string(2, '\x01'),                // truncated fixed32
        wireVarint((10ULL << 3) | 1ULL) + std::string(4, '\x01'),                // truncated fixed64
        std::string("\x00\x01", 2),                                              // field number 0 (varint)
        std::string("\x02\x00", 2),                                              // field number 0 (bytes)
        wireVarint((10ULL << 3) | 3ULL),                  // deprecated SGROUP wire type
        wireVarint((10ULL << 3) | 4ULL),                  // deprecated EGROUP wire type
        wireVarint((10ULL << 3) | 6ULL),                  // invalid wire type 6
        wireVarint((10ULL << 3) | 7ULL),                  // invalid wire type 7
        wireBytes(2, "bad-wire-type-for-version"),        // wrong wire type on Batch.version
        wireBytes(1, wireInt(1, 7)),                      // wrong wire type on Account.secret
        wireBytes(1, wireBytes(2, invalidUtf8)),          // invalid UTF-8 in Account.name
        wireBytes(1, wireBytes(3, truncatedUtf8)),        // truncated trailing UTF-8 in issuer
        wireBytes(1, std::string("\x12\x05\x61\x62", 4)), // truncated nested Account string
        tooManyAccounts,                                  // > MaxEntries accounts
    };
    for (const auto &payload : malformed)
        AERIS_THROWS(imports::parseMigrationBatch(asBytes(payload)), Error);
}

int main(int argc, char **argv) {
    try {
        registerFixtures();
    } catch (const std::exception &e) {
        std::cerr << "Cannot load fixture manifest: " << e.what() << '\n';
        return 1;
    }
    return test::runAll(argc, argv);
}
