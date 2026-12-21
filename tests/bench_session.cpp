#include "ui/window.h"
#include <chrono>
#include <iostream>
#include <map>
#include <nuski/core/fs.h>
#include <thread>

namespace {
using namespace aeris;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

struct BenchmarkKeys final : CredentialStore {
    std::map<std::string, SecretPtr> values;
    SecretPtr read(std::string_view id) override {
        return values.at(std::string(id));
    }
    void write(std::string_view id, ByteView key) override {
        values[std::string(id)] = secret({key.begin(), key.end()});
    }
    void remove(std::string_view id) override {
        values.erase(std::string(id));
    }
};

struct Directory {
    fs::path path = fs::temp_directory_path() / ("aeris-bench-" + nuski::core::uuidV4());
    ~Directory() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void seed(VaultStore &store) {
    Entries entries;
    for (int i = 0; i < 1000; ++i)
        entries.push_back(std::make_shared<Entry>("Synthetic issuer " + std::to_string(i),
                                                  "synthetic@example.test",
                                                  toBytes("12345678901234567890")));
    store.replace(entries);
}
} // namespace

int main() {
    using Timer = std::chrono::steady_clock;
    try {
        Directory directory;
        auto store = std::make_shared<VaultStore>(std::make_shared<BenchmarkKeys>(),
                                                  std::make_shared<DiskFiles>(directory.path));
        seed(*store);
        nuski::HeadlessEventLoop loop;
        auto start = Timer::now();
        Window window([store] { return store; }, loop, {}, false, directory.path / "prefs.ini");
        auto ready = window.collectionReady.connect([&] {
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Timer::now() - start);
            std::cout << "READY " << ms.count() << std::endl;
        });
        window.show();
        window.load();
        while (window.isBusy() && Timer::now() < start + 30s) {
            loop.runOnce();
            std::this_thread::sleep_for(1ms);
        }
        require(window.isReady() && window.model().rowCount() == 1000, window.statusText());
        window.close();
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
