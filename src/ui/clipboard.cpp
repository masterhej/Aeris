#include "clipboard.h"
#include "core/error.h"
#include <chrono>
#include <nuski/window/window.h>
#include <utility>

namespace aeris {
std::optional<ClipboardBackend::Token> WindowClipboardBackend::setText(std::string_view text) {
    require(window_ != nullptr, "Clipboard unavailable.");
    window_->setClipboardText(text);
    const auto token = window_->clipboardChangeToken();
    return token ? std::optional<Token>{token} : std::nullopt;
}

bool WindowClipboardBackend::owns(Token token) const {
    return window_ != nullptr && window_->ownsClipboard(token);
}

void WindowClipboardBackend::clearIfOwned(Token token) {
    if (window_)
        window_->clearClipboard(token);
}

template <class Clock> static std::int64_t milliseconds() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

CodeClipboard::CodeClipboard(ClipboardBackend &backend, OtpEngine::Clock clock, MillisecondClock monotonic,
                             MillisecondClock wall)
    : backend_(backend), engine_(std::move(clock)), monotonic_(std::move(monotonic)), wall_(std::move(wall)) {
    if (!monotonic_)
        monotonic_ = milliseconds<std::chrono::steady_clock>;
    if (!wall_)
        wall_ = milliseconds<std::chrono::system_clock>;
}

CodeClipboard::~CodeClipboard() {
    clear();
}

void CodeClipboard::copy(const Entry &entry) {
    auto code = engine_.current(entry);
    struct Erase {
        std::string &text;
        ~Erase() {
            wipe(text);
        }
    } erase{code.text};
    const auto mono = monotonic_(), wall = wall_();
    token_ = backend_.setText(code.text);
    copiedAt_ = mono;
    wallAt_ = wall;
}

bool CodeClipboard::owns() const {
    return token_ && backend_.owns(*token_);
}

void CodeClipboard::clear() {
    auto token = std::exchange(token_, std::nullopt);
    if (token && backend_.owns(*token))
        backend_.clearIfOwned(*token);
}

static bool elapsed(std::int64_t now, std::int64_t then) {
    return now >= then && std::uint64_t(now) - std::uint64_t(then) >= 30000;
}

void CodeClipboard::tick() {
    if (token_ && (elapsed(monotonic_(), copiedAt_) || elapsed(wall_(), wallAt_)))
        clear();
}
} // namespace aeris
