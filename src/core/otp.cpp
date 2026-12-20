#include "otp.h"
#include "error.h"
#include <array>
#include <chrono>
#include <utility>

namespace aeris {

OtpEngine::OtpEngine(Clock clock) : clock_(std::move(clock)) {
    if (!clock_)
        clock_ = [] {
            using namespace std::chrono;
            return floor<seconds>(system_clock::now().time_since_epoch()).count();
        };
}

Code OtpEngine::current(const Entry &e) const {
    return at(e, clock_());
}

static std::string steam(std::uint32_t value) {
    constexpr std::string_view alphabet = "23456789BCDFGHJKMNPQRTVWXY";
    std::string out;
    for (int i = 0; i < 5; ++i) {
        out += alphabet[value % alphabet.size()];
        value /= alphabet.size();
    }
    return out;
}

static std::uint32_t truncateMac(const Entry &e, std::uint64_t step) {
    std::array<std::uint8_t, 8> counter;
    for (auto it = counter.rbegin(); it != counter.rend(); ++it) {
        *it = static_cast<std::uint8_t>(step);
        step >>= 8;
    }
    auto mac = crypto::hmac(e.key->view(), counter, e.algorithm);
    const auto offset = mac.back() & 15u;
    std::uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i)
        value = (value << 8) | mac[offset + i];
    wipe(mac);
    return value & 0x7fffffffu;
}

Code OtpEngine::at(const Entry &e, std::int64_t seconds) {
    require(seconds >= 0, "System clock is before the Unix epoch.");
    auto value = truncateMac(e, static_cast<std::uint64_t>(seconds / e.period));
    const int remaining = e.period - static_cast<int>(seconds % e.period);
    if (e.type == TokenType::Steam)
        return {steam(value), remaining};
    std::string text(e.digits, '0');
    for (auto it = text.rbegin(); it != text.rend(); ++it) {
        *it = static_cast<char>('0' + value % 10);
        value /= 10;
    }
    return {std::move(text), remaining};
}

} // namespace aeris
