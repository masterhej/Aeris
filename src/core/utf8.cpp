#include "utf8.h"
#include "error.h"
#include <algorithm>
#include <bit>

namespace aeris::utf8 {

static bool isScalar(char32_t cp) {
    return cp <= 0x10ffff && (cp < 0xd800 || cp > 0xdfff);
}

bool nextCodePoint(std::string_view text, std::size_t &offset, char32_t &cp) {
    if (offset >= text.size())
        return false;
    const auto lead = static_cast<std::uint8_t>(text[offset]);
    if (lead < 0x80) {
        cp = lead;
        ++offset;
        return true;
    }

    const auto width = static_cast<std::size_t>(std::countl_one(lead));
    if (width < 2 || width > 4 || width > text.size() - offset)
        return false;
    char32_t value = lead & (0x7fu >> width);
    for (std::size_t i = 1; i < width; ++i) {
        const auto byte = static_cast<std::uint8_t>(text[offset + i]);
        if ((byte & 0xc0) != 0x80)
            return false;
        value = (value << 6) | (byte & 0x3f);
    }
    // Reject overlong encodings before advancing the caller's cursor.
    constexpr char32_t minimum[] = {0, 0, 0x80, 0x800, 0x10000};
    if (value < minimum[width] || !isScalar(value))
        return false;
    cp = value;
    offset += width;
    return true;
}

bool isValid(std::string_view text) {
    std::size_t offset = 0;
    char32_t cp;
    while (offset < text.size()) {
        if (!nextCodePoint(text, offset, cp))
            return false;
    }
    return true;
}

bool isValid(std::span<const std::uint8_t> bytes) {
    return isValid(std::string_view(reinterpret_cast<const char *>(bytes.data()), bytes.size()));
}

void appendCodePoint(std::string &out, char32_t cp) {
    require(isScalar(cp), "Invalid Unicode code point.");
    if (cp < 0x80) {
        out += static_cast<char>(cp);
        return;
    }
    if (cp < 0x800) {
        out += static_cast<char>(0xc0 | (cp >> 6));
    } else {
        if (cp < 0x10000) {
            out += static_cast<char>(0xe0 | (cp >> 12));
        } else {
            out += static_cast<char>(0xf0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3f));
        }
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
    }
    out += static_cast<char>(0x80 | (cp & 0x3f));
}

std::size_t utf16Length(std::string_view text) {
    std::size_t length = 0;
    std::size_t offset = 0;
    while (offset < text.size()) {
        char32_t cp;
        require(nextCodePoint(text, offset, cp), "Invalid UTF-8.");
        length += cp <= 0xffff ? 1 : 2;
    }
    return length;
}

std::string_view stripBom(std::string_view text) {
    return text.starts_with("\xef\xbb\xbf") ? text.substr(3) : text;
}

std::string_view trimAscii(std::string_view text) {
    constexpr std::string_view spaces = " \t\n\r\f\v";
    const auto first = text.find_first_not_of(spaces);
    if (first == text.npos)
        return {};
    return text.substr(first, text.find_last_not_of(spaces) - first + 1);
}

static char lowerAscii(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

std::string toLowerAscii(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), lowerAscii);
    return out;
}

std::string toUpperAscii(std::string_view text) {
    std::string out(text);
    for (auto &c : out) {
        if (c >= 'a' && c <= 'z')
            c -= 'a' - 'A';
    }
    return out;
}

bool equalsIgnoreCaseAscii(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](char left, char right) { return lowerAscii(left) == lowerAscii(right); });
}

bool isUnicodeWhitespace(char32_t cp) {
    constexpr std::u32string_view singles = U" \u0085\u00a0\u1680\u2028\u2029\u202f\u205f\u3000";
    return (cp >= 0x09 && cp <= 0x0d) || (cp >= 0x2000 && cp <= 0x200a) || singles.find(cp) != singles.npos;
}

char32_t simpleCaseFold(char32_t cp) {
    // Uppercase runs with a common offset to their lowercase equivalents.
    constexpr struct {
        char32_t first, last, delta;
    } ranges[] = {{U'A', U'Z', 32}, {U'À', U'Ö', 32}, {U'Ø', U'Þ', 32}, {U'Α', U'Ρ', 32},
                  {U'Σ', U'Ϋ', 32}, {U'А', U'Я', 32}, {U'Ѐ', U'Џ', 80}};
    for (const auto &range : ranges) {
        if (cp >= range.first && cp <= range.last)
            return cp + range.delta;
    }
    constexpr std::u32string_view upper = U"µŸſẞKÅΆΈΉΊΌΎΏς";
    constexpr std::u32string_view lower = U"μÿsßkåάέήίόύώσ";
    static_assert(upper.size() == lower.size());
    const auto index = upper.find(cp);
    return index == upper.npos ? cp : lower[index];
}

std::string caseFold(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    std::size_t offset = 0;
    while (offset < text.size()) {
        char32_t cp;
        require(nextCodePoint(text, offset, cp), "Invalid UTF-8.");
        appendCodePoint(out, simpleCaseFold(cp));
    }
    return out;
}

bool containsIgnoreCase(std::string_view haystack, std::string_view needle) {
    return caseFold(haystack).find(caseFold(needle)) != std::string::npos;
}

} // namespace aeris::utf8
