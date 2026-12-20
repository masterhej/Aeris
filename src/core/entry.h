#pragma once
#include "crypto.h"
#include <string>
#include <vector>

namespace aeris {

enum class TokenType { Totp, Steam };

class Entry final {
  public:
    Entry(std::string issuer, std::string account, Bytes key, std::string algorithm = "SHA1",
          int digits = 6, int period = 30, TokenType type = TokenType::Totp);
    const std::string issuer, account, algorithm;
    const SecretPtr key;
    const int digits, period;
    const TokenType type;
};

using EntryPtr = std::shared_ptr<const Entry>;
using Entries = std::vector<EntryPtr>;

} // namespace aeris
