#include "entry.h"
#include "error.h"
#include "utf8.h"
#include <utility>

namespace aeris {

Entry::Entry(std::string i, std::string a, Bytes k, std::string alg, int d, int p, TokenType t)
    : issuer(std::move(i)), account(std::move(a)), algorithm(std::move(alg)), key(secret(std::move(k))),
      digits(d), period(p), type(t) {
    // utf16Length also rejects malformed UTF-8.
    require(utf8::utf16Length(issuer) <= 1024 && utf8::utf16Length(account) <= 1024,
            "Account label exceeds supported length.");
    require(!key->bytes().empty() && key->bytes().size() <= 1024, "Invalid secret length.");
    require(algorithm == "SHA1" || algorithm == "SHA256" || algorithm == "SHA512",
            "Unsupported OTP algorithm.");
    require(digits >= 1 && digits <= 10, "Unsupported OTP digit count (1–10 supported).");
    require(period >= 1 && period <= 86400, "Unsupported OTP period (1–86400 seconds supported).");
    if (type == TokenType::Steam)
        require(algorithm == "SHA1" && digits == 5, "Invalid Steam parameters.");
}

} // namespace aeris
