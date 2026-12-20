#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace aeris::utf8 {

bool isValid(std::string_view text);
bool isValid(std::span<const std::uint8_t> bytes);
bool nextCodePoint(std::string_view text, std::size_t &offset, char32_t &cp);
void appendCodePoint(std::string &out, char32_t cp);
std::size_t utf16Length(std::string_view text);
std::string_view stripBom(std::string_view text);
std::string_view trimAscii(std::string_view text);
std::string toLowerAscii(std::string_view text);
std::string toUpperAscii(std::string_view text);
bool equalsIgnoreCaseAscii(std::string_view a, std::string_view b);
bool isUnicodeWhitespace(char32_t cp);
char32_t simpleCaseFold(char32_t cp);
std::string caseFold(std::string_view text);
bool containsIgnoreCase(std::string_view haystack, std::string_view needle);

} // namespace aeris::utf8
