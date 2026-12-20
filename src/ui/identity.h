#pragma once
#include <nuski/core/theme.h>
#include <string>
#include <string_view>

namespace aeris {
struct AccountIdentity {
    std::string letters;
    nuski::Color color;
    std::uint8_t mark;
    std::string brand;
};
AccountIdentity accountIdentity(std::string_view issuer, std::string_view account);
} // namespace aeris
