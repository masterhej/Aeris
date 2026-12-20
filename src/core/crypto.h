#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aeris {

using Bytes = std::vector<std::uint8_t>;
using ByteView = std::span<const std::uint8_t>;

void wipe(Bytes &bytes);
void wipe(std::string &text);

inline ByteView asBytes(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t *>(text.data()), text.size()};
}

inline Bytes toBytes(std::string_view text) {
    const auto view = asBytes(text);
    return {view.begin(), view.end()};
}

inline std::string_view asStringView(ByteView bytes) {
    return {reinterpret_cast<const char *>(bytes.data()), bytes.size()};
}

class Secret final {
  public:
    explicit Secret(Bytes bytes) : bytes_(std::move(bytes)) {}
    ~Secret() {
        wipe(bytes_);
    }
    Secret(const Secret &) = delete;
    Secret &operator=(const Secret &) = delete;
    const Bytes &bytes() const {
        return bytes_;
    }
    ByteView view() const {
        return bytes_;
    }

  private:
    Bytes bytes_;
};

using SecretPtr = std::shared_ptr<const Secret>;
SecretPtr secret(Bytes bytes);
SecretPtr secretFromString(std::string text);

namespace crypto {

Bytes random(std::size_t size);
Bytes base32(std::string_view text);
Bytes base64(std::string_view text);
std::string toBase64(ByteView data);
Bytes hex(std::string_view text);
std::string toHex(ByteView data);
Bytes hmac(ByteView key, ByteView data, std::string_view algorithm);
Bytes hash(ByteView data);
SecretPtr pbkdf(ByteView password, ByteView salt, int iterations, std::string_view algorithm);
SecretPtr scrypt(ByteView password, ByteView salt, std::uint64_t n, std::uint64_t r, std::uint64_t p);
SecretPtr argon(ByteView password, ByteView salt, std::uint64_t ops, std::uint64_t memory);
Bytes seal(ByteView plain, ByteView key, ByteView nonce, ByteView aad = {});
Bytes open(ByteView cipher, ByteView key, ByteView nonce, ByteView aad = {});
Bytes enteOpen(ByteView cipher, ByteView key, ByteView header);

} // namespace crypto
} // namespace aeris
