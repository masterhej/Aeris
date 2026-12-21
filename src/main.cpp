#include "core/paths.h"
#include "core/utf8.h"
#include "ui/window.h"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <nuski/agent/audits.h>
#include <nuski/agent/live_session.h>
#include <nuski/core/file_lock.h>
#include <nuski/core/fs.h>
#include <sodium.h>

namespace {
using namespace aeris;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;

struct Scene {
    const char *theme;
    const char *layout;
};
constexpr Scene scenes[] = {{"Light", "Compact"}, {"Dark", "Cards"},     {"Midnight", "List"},
                            {"Ocean", "Cards"},   {"Forest", "Compact"}, {"Violet", "Cards"},
                            {"Rose", "List"},     {"Paper", "Compact"},  {"System", "List"}};

Entries previewEntries() {
    Entries entries;
    for (const std::string issuer : {"Google", "GitHub", "Microsoft", "Proton", "Steam", "Cloudflare",
                                     "WordPress", "MongoDB", "Bitwarden"}) {
        const bool steam = issuer == "Steam";
        entries.push_back(
            std::make_shared<Entry>(issuer, "user@example.com", toBytes("synthetic gallery key " + issuer),
                                    "SHA1", steam ? 5 : 6, 30, steam ? TokenType::Steam : TokenType::Totp));
    }
    return entries;
}

void configure(Window &window, Scene scene) {
    window.setTheme(scene.theme);
    window.triggerAction(std::string("layout.") + scene.layout);
    window.resize(1000, window.layout() == AccountLayout::List ? 820 : 660);
}

int audit() {
    nuski::HeadlessEventLoop loop;
    Window window(previewEntries(), loop, [] { return 1700000000; });
    bool passed = true;
    for (auto scene : std::span(scenes).first<3>()) {
        configure(window, scene);
        nuski::gfx::DrawList frame;
        window.renderFrame(frame);
        auto report = nuski::agent::runAudits(window.root(), window.uiContext(), frame);
        std::cout << scene.theme << "/" << scene.layout << " " << report.toJson().serialize() << '\n';
        passed &= report.passed;
    }
    return passed ? 0 : 1;
}

int gallery(const fs::path &directory) {
    fs::create_directories(directory);
    nuski::HeadlessEventLoop loop;
    Window window(previewEntries(), loop, [] { return 1700000000; });
    for (auto scene : scenes) {
        configure(window, scene);
        auto filename = utf8::toLowerAscii(std::string(scene.theme) + "-" + scene.layout) + ".png";
        auto png = nuski::gfx::encodePng(window.renderImage(2));
        require(!png.empty() && nuski::core::AtomicFile::write(directory / filename, asStringView(png)),
                "Cannot write " + filename);
    }
    return 0;
}

std::unique_ptr<nuski::agent::LiveAgentSession> attachAgent(nuski::EventLoop &loop, Window &window) {
    const char *socket = std::getenv("AERIS_AGENT_SOCKET");
    if (!socket || !*socket)
        return {};
    nuski::agent::LiveSessionOptions options;
    options.socketPath = socket;
    auto session = std::make_unique<nuski::agent::LiveAgentSession>(loop, window.root(), window.uiContext(),
                                                                    &window.nativeWindow(), options);
    std::string error;
    if (!session->start(&error))
        std::cerr << "Cannot start agent session. " << error << '\n';
    return session;
}

struct Startup {
    Clock::time_point start = Clock::now();
    bool report = false, smoke = false;
    int exitCode = 0;

    void watch(Window &window, nuski::EventLoop &loop) {
        if (report)
            window.root().keep(window.collectionReady.connect([this] {
                auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
                std::cout << "Startup ready: " << ms.count() << " ms" << std::endl;
            }));
        if (!smoke)
            return;
        auto self = nuski::WeakRef<Window>(window);
        window.root().keep(window.collectionReady.connect(
            [&loop, self] { loop.addTimer(100, false, [self] { self.invoke(&Window::close); }); }));
        window.root().keep(window.operationFailed.connect([this, &loop] {
            exitCode = 1;
            loop.quit();
        }));
        loop.addTimer(30000, false, [this, &loop, self] {
            if (self.alive()) {
                exitCode = 2;
                loop.quit();
            }
        });
    }
};

int desktop(Startup startup) {
    const auto directory = paths::appDataDir();
    fs::create_directories(directory);
    nuski::core::FileLock lock(directory / "aeris.lock");
    require(lock.tryLock(), "Aeris is already running, or its data directory is unavailable.");
    nuski::EventLoop loop;
    auto native = Window::Native::createNative(Window::config(), loop);
    require(bool(native), "Cannot create a native window.");
    Window window(
        [directory] {
            return std::make_shared<VaultStore>(std::make_shared<SystemCredentials>(),
                                                std::make_shared<DiskFiles>(directory));
        },
        loop, std::move(native), true);
    startup.watch(window, loop);
    auto agent = attachAgent(loop, window);
    window.show();
    loop.post(nuski::WeakRef<Window>(window), &Window::load);
    loop.run();
    return startup.exitCode;
}

int run(int argc, char **argv) {
    Startup startup;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help") {
            std::cout << "Usage: aeris [--startup-report] [--smoke-test] [--headless-audit] "
                         "[--capture-gallery <dir>] [--version] [--help]\n";
            return 0;
        }
        if (arg == "--version") {
            std::cout << "Aeris " AERIS_VERSION "\n";
            return 0;
        }
        if (arg == "--headless-audit")
            return audit();
        if (arg == "--capture-gallery") {
            require(++i < argc, "Missing gallery directory.");
            return gallery(argv[i]);
        }
        if (arg == "--startup-report")
            startup.report = true;
        else if (arg == "--smoke-test")
            startup.smoke = true;
        else
            throw Error("Unknown option. Use --help for usage.");
    }
    return desktop(startup);
}
} // namespace

int main(int argc, char **argv) {
    try {
        aeris::require(sodium_init() >= 0, "Cannot initialize libsodium.");
        return run(argc, argv);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
