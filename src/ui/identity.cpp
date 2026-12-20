#include "identity.h"
#include "core/crypto.h"
#include "core/utf8.h"
#include <algorithm>
#include <cmath>
#include <nuski/core/unicode_norm.h>
#include <nuski/gfx/text_layout.h>

namespace aeris {
static bool separator(char32_t c) {
    constexpr std::u32string_view punctuation = U"@._-";
    return utf8::isUnicodeWhitespace(c) || punctuation.find(c) != punctuation.npos;
}

static bool adjacentLatinPair(char32_t c) {
    if (c < 0x100 || c > 0x24f)
        return false;
    if (utf8::simpleCaseFold(c - 1) == c)
        return true;
    // The core's simple fold omits most Latin Extended-A/B pairs.
    std::string candidate, lower;
    utf8::appendCodePoint(candidate, c - 1);
    utf8::appendCodePoint(lower, c);
    return nuski::core::toLower(candidate) == lower;
}

static char32_t capital(char32_t c) {
    constexpr std::u32string_view lower = U"ςÿάέήίόύώΐΰ";
    constexpr std::u32string_view upper = U"ΣŸΆΈΉΊΌΎΏΪΫ";
    static_assert(lower.size() == upper.size());
    if (auto i = lower.find(c); i != lower.npos)
        return upper[i];
    for (char32_t delta : {32, 80}) {
        if (c >= delta && utf8::simpleCaseFold(c - delta) == c)
            return c - delta;
    }
    return adjacentLatinPair(c) ? c - 1 : c;
}

static std::string upperInitial(std::string_view cluster) {
    if (cluster.empty())
        return {};
    auto first = nuski::gfx::decodeUtf8(cluster, 0);
    std::string result;
    utf8::appendCodePoint(result, capital(first.codepoint));
    if (first.codepoint == U'ΐ' || first.codepoint == U'ΰ')
        utf8::appendCodePoint(result, U'\u0301');
    result += cluster.substr(first.next_byte);
    return result;
}

static std::string initials(std::string_view text) {
    if (!utf8::isValid(text))
        return "?";
    std::string_view first, last, camel;
    bool start = true;
    for (std::size_t i = 0; i < text.size();) {
        auto end = nuski::gfx::nextGrapheme(text, i);
        auto group = text.substr(i, end - i);
        i = end;
        if (separator(nuski::gfx::decodeUtf8(group, 0).codepoint)) {
            start = true;
            continue;
        }
        if (start) {
            (first.empty() ? first : last) = group;
        } else if (camel.empty() && nuski::core::toLower(group) != group) {
            camel = group;
        }
        start = false;
    }
    if (first.empty())
        return "?";
    return upperInitial(first) + upperInitial(last.empty() ? camel : last);
}

// HSV with saturation 170/255 and value 112/255.
static nuski::Color badgeColor(int hue) {
    auto channel = [hue](int offset) {
        double k = std::fmod(hue / 60.0 + offset, 6.);
        double amount = std::clamp(std::min(k, 4. - k), 0., 1.);
        return std::uint8_t(std::lround(112 * (1 - 170. / 255 * amount)));
    };
    return {channel(5), channel(3), channel(1)};
}

AccountIdentity accountIdentity(std::string_view issuer, std::string_view account) {
    std::string label(issuer);
    label += '\0';
    label += account;
    const auto hash = crypto::hash(asBytes(label));
    return {initials(issuer.empty() ? account : issuer),
            badgeColor((hash[0] * 256 + hash[1]) % 360),
            hash[2],
            {}};
}
} // namespace aeris
