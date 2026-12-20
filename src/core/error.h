#pragma once
#include <stdexcept>
#include <string>
#include <utility>

namespace aeris {

enum class ErrorKind { Invalid, PasswordRequired, Ambiguous, Storage };

class Error final : public std::runtime_error {
  public:
    explicit Error(std::string message, ErrorKind kind = ErrorKind::Invalid)
        : std::runtime_error(message), message_(std::move(message)), kind_(kind) {}
    const std::string &message() const {
        return message_;
    }
    ErrorKind kind() const {
        return kind_;
    }

  private:
    std::string message_;
    ErrorKind kind_;
};

inline void require(bool valid, const char *message) {
    if (!valid)
        throw Error(message);
}

inline void require(bool valid, const std::string &message) {
    if (!valid)
        throw Error(message);
}

} // namespace aeris
