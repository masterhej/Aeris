#pragma once
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#if defined(__APPLE__) || defined(__GLIBC__)
#include <csignal>
#include <execinfo.h>
#include <unistd.h>
#endif

namespace aeris::test {

inline const char *&activeCaseName() noexcept {
    static const char *name = "startup";
    return name;
}

#if defined(__APPLE__) || defined(__GLIBC__)
inline void writeStderr(const char *text) noexcept {
    if (!text)
        return;
    const auto ignored = ::write(STDERR_FILENO, text, std::strlen(text));
    (void)ignored;
}

inline void crashHandler(int sig) noexcept {
    writeStderr("\n[CRASH] case=");
    writeStderr(activeCaseName());
    writeStderr("\n");
    void *frames[64]{};
    const int count = ::backtrace(frames, 64);
    ::backtrace_symbols_fd(frames, count, STDERR_FILENO);
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

inline bool installCrashHandlers() noexcept {
    std::signal(SIGSEGV, crashHandler);
    std::signal(SIGBUS, crashHandler);
    std::signal(SIGILL, crashHandler);
    std::signal(SIGABRT, crashHandler);
    return true;
}

inline const bool kCrashHandlersInstalled = installCrashHandlers();
#endif

struct Failure final : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Case {
    std::string name;
    std::function<void()> fn;
};

inline std::vector<Case> &registry() {
    static std::vector<Case> cases;
    return cases;
}

struct Registrar {
    Registrar(const char *name, std::function<void()> fn) {
        registry().push_back({name, std::move(fn)});
    }
};

inline void fail(const char *file, int line, const std::string &message) {
    std::ostringstream out;
    out << file << ":" << line << ": " << message;
    throw Failure(out.str());
}

inline void check(bool condition, const char *expr, const char *file, int line) {
    if (!condition)
        fail(file, line, std::string("check failed: ") + expr);
}

inline bool matchesFilter(std::string_view name, const std::vector<std::string> &filters) {
    if (filters.empty())
        return true;
    for (const auto &filter : filters) {
        if (name == filter || name.find(filter) != std::string_view::npos)
            return true;
    }
    return false;
}

inline int runCase(const Case &testCase) {
    activeCaseName() = testCase.name.c_str();
    try {
        testCase.fn();
        activeCaseName() = "between-cases";
        std::cout << "[PASS] " << testCase.name << std::endl;
        return 0;
    } catch (const std::exception &ex) {
        activeCaseName() = "between-cases";
        std::cerr << "[FAIL] " << testCase.name << ": " << ex.what() << std::endl;
        return 1;
    }
}

inline int runAll(int argc, char **argv) {
    std::vector<std::string> filters;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (!arg.empty() && arg[0] != '-')
            filters.emplace_back(arg);
    }
    int passed = 0;
    int failed = 0;
    for (const auto &testCase : registry()) {
        if (!matchesFilter(testCase.name, filters))
            continue;
        if (runCase(testCase) == 0)
            ++passed;
        else
            ++failed;
    }
    if (passed == 0 && failed == 0) {
        std::cerr << "No tests matched filter.\n";
        return 1;
    }
    std::cout << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}

} // namespace aeris::test

#define AERIS_TEST(name)                                                                           \
    static void aeris_test_fn_##name();                                                            \
    static const ::aeris::test::Registrar aeris_test_reg_##name(#name, aeris_test_fn_##name);      \
    static void aeris_test_fn_##name()

#define AERIS_CHECK(expr) ::aeris::test::check(static_cast<bool>(expr), #expr, __FILE__, __LINE__)

#define AERIS_EQ(actual, expected)                                                                 \
    do {                                                                                           \
        const auto &aeris_act_ = (actual);                                                         \
        const auto &aeris_exp_ = (expected);                                                       \
        if (!(aeris_act_ == aeris_exp_)) {                                                         \
            std::ostringstream aeris_msg_;                                                         \
            aeris_msg_ << #actual << " != " << #expected;                                          \
            ::aeris::test::fail(__FILE__, __LINE__, aeris_msg_.str());                             \
        }                                                                                          \
    } while (0)

#define AERIS_THROWS(expr, exception_type)                                                         \
    do {                                                                                           \
        bool aeris_threw_ = false;                                                                 \
        try {                                                                                      \
            (void)(expr);                                                                          \
        } catch (const exception_type &) {                                                         \
            aeris_threw_ = true;                                                                   \
        }                                                                                          \
        if (!aeris_threw_)                                                                         \
            ::aeris::test::fail(__FILE__, __LINE__,                                                \
                                std::string("expected exception " #exception_type " from ") +      \
                                    #expr);                                                        \
    } while (0)

#define AERIS_FAIL(message) ::aeris::test::fail(__FILE__, __LINE__, (message))

#define AERIS_MAIN()                                                                               \
    int main(int argc, char **argv) {                                                              \
        return ::aeris::test::runAll(argc, argv);                                                  \
    }
