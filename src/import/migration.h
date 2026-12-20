#pragma once
#include "core/crypto.h"
#include <cstdint>
#include <string>
#include <vector>

namespace aeris::imports {

// Wire fields independently transcribed for Google Authenticator migration interoperability.
struct MigrationAccount {
    Bytes secret;
    std::string name;
    std::string issuer;
    std::int32_t algorithm = 0;
    std::int32_t digits = 0;
    std::int32_t type = 0;
    std::int64_t counter = 0;
};

struct MigrationBatch {
    std::vector<MigrationAccount> accounts;
    std::int32_t version = 0;
    std::int32_t size = 0;
    std::int32_t index = 0;
    std::int32_t id = 0;
};

MigrationBatch parseMigrationBatch(ByteView data);

} // namespace aeris::imports
