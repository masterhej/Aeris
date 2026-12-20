#pragma once
#include "entry.h"
#include <cstdint>
#include <functional>
#include <string>

namespace aeris {

struct Code {
    std::string text;
    int remaining;
};

class OtpEngine final {
  public:
    using Clock = std::function<std::int64_t()>;
    explicit OtpEngine(Clock clock = {});
    Code current(const Entry &entry) const;
    static Code at(const Entry &entry, std::int64_t seconds);

  private:
    Clock clock_;
};

} // namespace aeris
