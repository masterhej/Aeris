#include <nuski/core/json.h>

// Provide the names expected by helpers.h for Nuski versions with nested JSON types.
namespace nuski::core {
using JsonObject = JsonValue::Object;
using JsonArray = JsonValue::Array;
} // namespace nuski::core

#include "helpers.h"
#include <algorithm>
#include <zip.h>
namespace aeris::imports {
ImportResult andOtp(ByteView data, const ImportOptions &options) {
    if (options.hint == FormatHint::Auto)
        throw Error("This binary file has no format marker. Select the andOTP backup format.",
                    ErrorKind::Ambiguous);
    const auto &pw = password(options);
    SecretPtr key;
    std::size_t offset = 0;
    if (options.hint == FormatHint::AndOtpLegacy)
        key = secret(crypto::hash(pw));
    else {
        require(data.size() >= 44, "Truncated andOTP backup.");
        std::uint32_t iterations = 0;
        for (auto byte : data.first(4))
            iterations = (iterations << 8) | byte;
        require(iterations <= 10000000, "Unsupported andOTP KDF work requirement.");
        key = crypto::pbkdf(pw, data.subspan(4, 12), int(iterations), "SHA1");
        offset = 16;
    }
    require(data.size() >= offset + 28, "Truncated andOTP backup.");
    auto plain = secret(crypto::open(data.subspan(offset + 12), key->bytes(), data.subspan(offset, 12)));
    auto doc = json(plain->bytes());
    require(doc.getIf<JsonArray>() != nullptr, "Malformed andOTP backup.");
    return records(array(doc));
}

struct RaivoMember {
    zip_uint64_t index;
    zip_uint64_t size;
    bool encrypted;
};

static RaivoMember findRaivo(zip_t *archive) {
    const auto count = zip_get_num_entries(archive, 0);
    require(count >= 1 && count <= 64, "ZIP contains too many members.");
    constexpr auto required = ZIP_STAT_NAME | ZIP_STAT_SIZE | ZIP_STAT_ENCRYPTION_METHOD;
    RaivoMember match{};
    int found = 0;
    zip_uint64_t total = 0;
    for (zip_int64_t i = 0; i < count; ++i) {
        zip_stat_t st;
        zip_stat_init(&st);
        require(zip_stat_index(archive, zip_uint64_t(i), 0, &st) == 0, "Invalid ZIP directory.");
        require((st.valid & required) == required && st.name != nullptr, "Invalid ZIP member.");
        require(st.size <= zip_uint64_t(Importer::MaxFile), "ZIP member exceeds the 16 MiB limit.");
        total += st.size;
        if (std::string_view(st.name) == "raivo-otp-export.json") {
            match = {zip_uint64_t(i), st.size, st.encryption_method != ZIP_EM_NONE};
            ++found;
        }
    }
    require(total <= 64 * 1024 * 1024, "ZIP expansion exceeds the 64 MiB limit.");
    require(found == 1, "ZIP must contain one raivo-otp-export.json member.");
    return match;
}

struct ZipBuffer {
    Bytes bytes;
    ~ZipBuffer() {
        wipe(bytes);
    }
};

static JsonValue readMember(zip_file_t *file, zip_uint64_t size) {
    ZipBuffer buffer{Bytes(static_cast<std::size_t>(size))};
    zip_uint64_t done = 0;
    while (done < size) {
        auto n = zip_fread(file, buffer.bytes.data() + done, size - done);
        require(n > 0, "Wrong password or damaged Raivo ZIP.");
        done += static_cast<zip_uint64_t>(n);
    }
    char end = 0;
    require(zip_fread(file, &end, 1) == 0, "Damaged Raivo ZIP member.");
    return json(buffer.bytes);
}

ImportResult raivoZip(ByteView data, const ImportOptions &options) {
    auto *source = zip_source_buffer_create(data.data(), data.size(), 0, nullptr);
    require(source != nullptr, "Unable to read ZIP.");
    auto *raw = zip_open_from_source(source, ZIP_RDONLY, nullptr);
    if (!raw) {
        zip_source_free(source);
        throw Error("Malformed ZIP archive.");
    }
    std::unique_ptr<zip_t, decltype(&zip_discard)> archive(raw, zip_discard);
    const auto member = findRaivo(raw);
    ZipBuffer terminated;
    const char *pw = nullptr;
    if (member.encrypted) {
        const auto &p = password(options);
        require(std::ranges::find(p, 0) == p.end(), "ZIP passwords cannot contain a NUL character.");
        terminated.bytes.reserve(p.size() + 1);
        terminated.bytes.assign(p.begin(), p.end());
        terminated.bytes.push_back(0);
        pw = reinterpret_cast<const char *>(terminated.bytes.data());
    }
    std::unique_ptr<zip_file_t, decltype(&zip_fclose)> file(
        zip_fopen_index_encrypted(raw, member.index, 0, pw), zip_fclose);
    require(bool(file), "Wrong password or damaged Raivo ZIP.");
    auto doc = readMember(file.get(), member.size);
    require(doc.getIf<JsonArray>() != nullptr, "Malformed Raivo export.");
    auto r = records(array(doc));
    require(r.source == "Raivo OTP", "ZIP does not contain a Raivo export.");
    return r;
}
} // namespace aeris::imports
