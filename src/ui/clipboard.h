#pragma once
#include "core/otp.h"
#include <optional>

namespace nuski::window {
class Window;
}

namespace aeris {
class ClipboardBackend {
  public:
    using Token = std::uint64_t;
    virtual ~ClipboardBackend() = default;
    virtual std::optional<Token> setText(std::string_view text) = 0;
    virtual bool owns(Token token) const = 0;
    virtual void clearIfOwned(Token token) = 0;
};

class WindowClipboardBackend final : public ClipboardBackend {
  public:
    explicit WindowClipboardBackend(nuski::window::Window *window) : window_(window) {}
    std::optional<Token> setText(std::string_view text) override;
    bool owns(Token token) const override;
    void clearIfOwned(Token token) override;

  private:
    nuski::window::Window *window_;
};

class CodeClipboard final {
  public:
    using MillisecondClock = std::function<std::int64_t()>;
    explicit CodeClipboard(ClipboardBackend &backend, OtpEngine::Clock clock = {},
                           MillisecondClock monotonic = {}, MillisecondClock wall = {});
    ~CodeClipboard();
    CodeClipboard(const CodeClipboard &) = delete;
    CodeClipboard &operator=(const CodeClipboard &) = delete;
    void copy(const Entry &entry);
    void tick();
    void clear();
    bool owns() const;

  private:
    ClipboardBackend &backend_;
    OtpEngine engine_;
    MillisecondClock monotonic_, wall_;
    std::optional<ClipboardBackend::Token> token_;
    std::int64_t copiedAt_{}, wallAt_{};
};
} // namespace aeris
