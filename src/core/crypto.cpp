#include "crypto.h"
#include "error.h"
#include <algorithm>
#include <array>
#include <limits>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <sodium.h>
#include <utility>

namespace aeris {

static void ensureSodium() {
    static const int status = sodium_init();
    require(status >= 0, "Cryptographic library initialization failed.");
}

void wipe(Bytes &bytes) {
    ensureSodium();
    if (!bytes.empty())
        sodium_memzero(bytes.data(), bytes.size());
    bytes.clear();
}

void wipe(std::string &text) {
    ensureSodium();
    if (!text.empty())
        sodium_memzero(text.data(), text.size());
    text.clear();
}

// Keep intermediate keys and unauthenticated plaintext covered on exception paths.
struct SensitiveBuffer {
    explicit SensitiveBuffer(std::size_t size) : bytes(size) {}
    ~SensitiveBuffer() {
        wipe(bytes);
    }
    Bytes bytes;
};

SecretPtr secret(Bytes bytes) {
    return std::make_shared<Secret>(std::move(bytes));
}

SecretPtr secretFromString(std::string text) {
    auto bytes = toBytes(text);
    wipe(text);
    return secret(std::move(bytes));
}

namespace crypto {

using Context = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

static const EVP_MD *digest(std::string_view algorithm) {
    if (algorithm == "SHA1")
        return EVP_sha1();
    if (algorithm == "SHA256")
        return EVP_sha256();
    if (algorithm == "SHA512")
        return EVP_sha512();
    throw Error("Unsupported hash algorithm.");
}

static int checkedLength(std::size_t size, const char *message) {
    require(size <= std::numeric_limits<int>::max(), message);
    return static_cast<int>(size);
}

Bytes random(std::size_t size) {
    const auto length = checkedLength(size, "Random generator failed.");
    Bytes out(size);
    if (size)
        require(RAND_bytes(out.data(), length) == 1, "Random generator failed.");
    return out;
}

static void checkBase32Length(std::size_t digits, std::size_t padding) {
    require(digits != 0 && padding <= 6, "Malformed base32 secret.");
    constexpr bool valid[] = {true, false, true, false, true, true, false, true};
    require(valid[digits % 8], "Malformed base32 length.");
    if (padding)
        require((digits + padding) % 8 == 0, "Malformed base32 padding.");
}

static bool base32Separator(char c) {
    return c == ' ' || c == '-';
}

static std::uint32_t base32Digit(char c) {
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    if (c >= 'a' && c <= 'z')
        c -= 'a' - 'A';
    const auto digit = alphabet.find(c);
    require(digit != alphabet.npos, "Malformed base32 secret.");
    return static_cast<std::uint32_t>(digit);
}

Bytes base32(std::string_view text) {
    const auto size = text.size() - std::count_if(text.begin(), text.end(), base32Separator);
    require(size <= 2048, "Secret exceeds the supported size.");
    SensitiveBuffer out(0);
    out.bytes.reserve(size * 5 / 8);
    std::size_t padding = 0;
    std::uint32_t buffer = 0;
    unsigned bits = 0;
    for (char c : text) {
        if (base32Separator(c))
            continue;
        if (c == '=') {
            ++padding;
            continue;
        }
        require(padding == 0, "Malformed base32 secret.");
        buffer = (buffer << 5) | base32Digit(c);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            out.bytes.push_back(static_cast<std::uint8_t>(buffer >> bits));
        }
    }
    checkBase32Length(size - padding, padding);
    require((buffer & ((1u << bits) - 1)) == 0, "Malformed base32 trailing bits.");
    require(!out.bytes.empty(), "Empty secret.");
    return std::move(out.bytes);
}

Bytes base64(std::string_view text) {
    if (text.empty())
        return {};
    require(text.size() % 4 == 0, "Malformed base64 data.");
    SensitiveBuffer out(text.size() / 4 * 3);
    std::size_t length = 0;
    // ORIGINAL requires padding and zero unused bits. No ignored characters or trailing input.
    require(sodium_base642bin(out.bytes.data(), out.bytes.size(), text.data(), text.size(), nullptr, &length,
                              nullptr, sodium_base64_VARIANT_ORIGINAL) == 0,
            "Malformed base64 data.");
    out.bytes.resize(length);
    return std::move(out.bytes);
}

std::string toBase64(ByteView data) {
    if (data.empty())
        return {};
    constexpr int variant = sodium_base64_VARIANT_ORIGINAL;
    std::string out(sodium_base64_ENCODED_LEN(data.size(), variant), '\0');
    sodium_bin2base64(out.data(), out.size(), data.data(), data.size(), variant);
    out.pop_back();
    return out;
}

Bytes hex(std::string_view text) {
    if (text.empty())
        return {};
    require(text.size() % 2 == 0, "Malformed hexadecimal data.");
    SensitiveBuffer out(text.size() / 2);
    require(sodium_hex2bin(out.bytes.data(), out.bytes.size(), text.data(), text.size(), nullptr, nullptr,
                           nullptr) == 0,
            "Malformed hexadecimal data.");
    return std::move(out.bytes);
}

std::string toHex(ByteView data) {
    if (data.empty())
        return {};
    std::string out(data.size() * 2 + 1, '\0');
    sodium_bin2hex(out.data(), out.size(), data.data(), data.size());
    out.pop_back();
    return out;
}

Bytes hmac(ByteView key, ByteView data, std::string_view algorithm) {
    Bytes out(EVP_MAX_MD_SIZE);
    unsigned int length = 0;
    const auto keySize = checkedLength(key.size(), "OTP computation failed.");
    const std::uint8_t empty = 0;
    require(HMAC(digest(algorithm), key.empty() ? &empty : key.data(), keySize, data.data(), data.size(),
                 out.data(), &length) != nullptr,
            "OTP computation failed.");
    out.resize(length);
    return out;
}

Bytes hash(ByteView data) {
    Bytes out(32);
    unsigned int size = 0;
    require(EVP_Digest(data.data(), data.size(), out.data(), &size, EVP_sha256(), nullptr) == 1,
            "Hash computation failed.");
    return out;
}

static const char *passwordData(ByteView password) {
    return password.empty() ? "" : asStringView(password).data();
}

SecretPtr pbkdf(ByteView password, ByteView salt, int iterations, std::string_view algorithm) {
    require(iterations > 0 && iterations <= 10000000, "PBKDF work requirement exceeds supported limits.");
    require(!salt.empty() && salt.size() <= 1024, "Invalid KDF salt.");
    const auto length = checkedLength(password.size(), "Key derivation failed.");
    SensitiveBuffer key(32);
    require(PKCS5_PBKDF2_HMAC(passwordData(password), length, salt.data(), static_cast<int>(salt.size()),
                              iterations, digest(algorithm), 32, key.bytes.data()) == 1,
            "Key derivation failed.");
    return secret(std::move(key.bytes));
}

SecretPtr scrypt(ByteView password, ByteView salt, std::uint64_t n, std::uint64_t r, std::uint64_t p) {
    require(n >= 2 && n <= 1048576 && (n & (n - 1)) == 0, "Unsupported scrypt cost.");
    require(r >= 1 && r <= 32 && p >= 1 && p <= 16, "Unsupported scrypt parameters.");
    require(n * r <= 2097152 && n * r * p <= 8388608, "scrypt work requirement exceeds supported limits.");
    require(salt.size() >= 8 && salt.size() <= 1024, "Invalid scrypt salt.");
    SensitiveBuffer key(32);
    require(EVP_PBE_scrypt(passwordData(password), password.size(), salt.data(), salt.size(), n, r, p,
                           300ULL * 1024 * 1024, key.bytes.data(), key.bytes.size()) == 1,
            "Key derivation failed.");
    return secret(std::move(key.bytes));
}

SecretPtr argon(ByteView password, ByteView salt, std::uint64_t ops, std::uint64_t memory) {
    ensureSodium();
    require(salt.size() == crypto_pwhash_SALTBYTES, "Invalid Argon2 salt.");
    require(ops >= 1 && ops <= 10, "Unsupported Argon2 work requirement.");
    require(memory >= 8192 && memory <= 1073741824 && memory * ops <= 4294967296ULL,
            "Argon2 memory requirement exceeds supported limits.");
    SensitiveBuffer key(32);
    require(crypto_pwhash(key.bytes.data(), key.bytes.size(), passwordData(password), password.size(),
                          salt.data(), ops, static_cast<std::size_t>(memory),
                          crypto_pwhash_ALG_ARGON2ID13) == 0,
            "Insufficient memory for key derivation.");
    return secret(std::move(key.bytes));
}

static Context context(ByteView key, ByteView nonce, bool encrypt, ByteView aad) {
    require(key.size() == 32 && nonce.size() == 12, "Invalid encryption parameters.");
    Context ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    require(bool(ctx), "Unable to allocate cipher.");
    require(EVP_CipherInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key.data(), nonce.data(), encrypt) == 1,
            "Unable to initialize cipher.");
    if (!aad.empty()) {
        int n = 0;
        const auto size = checkedLength(aad.size(), "Invalid associated data.");
        require(EVP_CipherUpdate(ctx.get(), nullptr, &n, aad.data(), size) == 1, "Invalid associated data.");
    }
    return ctx;
}

Bytes seal(ByteView plain, ByteView key, ByteView nonce, ByteView aad) {
    auto ctx = context(key, nonce, true, aad);
    const auto length = checkedLength(plain.size(), "Encryption failed.");
    Bytes out(plain.size() + 32);
    int n = 0;
    int tail = 0;
    require(EVP_EncryptUpdate(ctx.get(), out.data(), &n, plain.data(), length) == 1, "Encryption failed.");
    require(EVP_EncryptFinal_ex(ctx.get(), out.data() + n, &tail) == 1, "Encryption failed.");
    out.resize(static_cast<std::size_t>(n) + tail + 16);
    require(EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, 16, out.data() + n + tail) == 1,
            "Encryption failed.");
    return out;
}

Bytes open(ByteView cipher, ByteView key, ByteView nonce, ByteView aad) {
    require(cipher.size() >= 16, "Truncated encrypted data.");
    auto ctx = context(key, nonce, false, aad);
    const auto length = checkedLength(cipher.size() - 16, "Decryption failed.");
    SensitiveBuffer out(cipher.size());
    int n = 0;
    int tail = 0;
    require(EVP_DecryptUpdate(ctx.get(), out.bytes.data(), &n, cipher.data(), length) == 1,
            "Decryption failed.");
    std::array<std::uint8_t, 16> tag;
    std::copy_n(cipher.data() + length, tag.size(), tag.begin());
    require(EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, 16, tag.data()) == 1,
            "Invalid authentication tag.");
    require(EVP_DecryptFinal_ex(ctx.get(), out.bytes.data() + n, &tail) == 1,
            "Wrong password or damaged encrypted data.");
    out.bytes.resize(static_cast<std::size_t>(n) + tail);
    return std::move(out.bytes);
}

Bytes enteOpen(ByteView cipher, ByteView key, ByteView header) {
    ensureSodium();
    require(key.size() == 32 && header.size() == crypto_secretstream_xchacha20poly1305_HEADERBYTES,
            "Invalid Ente encryption parameters.");
    require(cipher.size() >= crypto_secretstream_xchacha20poly1305_ABYTES, "Truncated Ente export.");
    SensitiveBuffer out(cipher.size());
    crypto_secretstream_xchacha20poly1305_state state;
    require(crypto_secretstream_xchacha20poly1305_init_pull(&state, header.data(), key.data()) == 0,
            "Invalid Ente stream.");
    unsigned long long length = 0;
    unsigned char tag = 0;
    const auto status = crypto_secretstream_xchacha20poly1305_pull(&state, out.bytes.data(), &length, &tag,
                                                                   cipher.data(), cipher.size(), nullptr, 0);
    sodium_memzero(&state, sizeof state);
    require(status == 0 && (tag == crypto_secretstream_xchacha20poly1305_TAG_FINAL ||
                            tag == crypto_secretstream_xchacha20poly1305_TAG_MESSAGE),
            "Wrong password or damaged Ente export.");
    out.bytes.resize(static_cast<std::size_t>(length));
    return std::move(out.bytes);
}

} // namespace crypto
} // namespace aeris
