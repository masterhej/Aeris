#include "core/error.h"
#include "storage/vault.h"
#include <algorithm>
#include <cstdio>
#include <exception>
#include <nuski/core/fs.h>
#include <thread>

using namespace aeris;
namespace fs = std::filesystem;

template <class F> static void worker(F operation) {
    std::exception_ptr failure;
    std::thread thread([&] {
        try {
            operation();
        } catch (...) {
            failure = std::current_exception();
        }
    });
    thread.join();
    if (failure)
        std::rethrow_exception(failure);
}

struct TempDir {
    fs::path path = fs::temp_directory_path() / ("aeris-probe-" + nuski::core::uuidV4());
    TempDir() {
        require(fs::create_directory(path), "Could not create synthetic vault directory.");
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

static void vaultRoundTrip() {
    TempDir dir;
    VaultStore store(std::make_shared<SystemCredentials>(), std::make_shared<DiskFiles>(dir.path));
    Entries entries{std::make_shared<Entry>("Synthetic A", "test", toBytes("first test key")),
                    std::make_shared<Entry>("Synthetic B", "test", toBytes("second test key"))};
    try {
        for (int i = 0; i < 4; ++i) {
            worker([&] { store.replace(entries); });
            worker([&] {
                auto loaded = store.load().entries;
                require(loaded.size() == entries.size() && loaded.front()->issuer == entries.front()->issuer,
                        "Stored order mismatch.");
            });
            std::swap(entries[0], entries[1]);
        }
        worker([&] { store.clear(); });
    } catch (...) {
        try {
            worker([&] { store.clear(); });
        } catch (...) {
        }
        throw;
    }
    std::puts("Synthetic vault import/load/reorder/delete passed across fresh worker threads.");
}

static bool keyRoundTrip(bool unavailable) {
    auto id = nuski::core::uuidV4();
    auto key = secret(crypto::random(32));
    SystemCredentials keys;
    try {
        worker([&] { keys.write(id, key->view()); });
    } catch (const Error &error) {
        if (unavailable && error.kind() == ErrorKind::Storage) {
            std::puts("Unavailable keyring rejected the write.");
            return false;
        }
        throw;
    }
    try {
        worker([&] { require(keys.read(id)->bytes() == key->bytes(), "Keychain read mismatch."); });
    } catch (...) {
        worker([&] { keys.remove(id); });
        throw;
    }
    worker([&] { keys.remove(id); });
    std::puts("Keychain write/read/delete passed.");
    return true;
}

int main(int argc, char **argv) {
    bool unavailable =
        std::find(argv + 1, argv + argc, std::string_view("--expect-unavailable")) != argv + argc;
    try {
        if (!keyRoundTrip(unavailable))
            return 0;
        if (unavailable)
            return 1;
        vaultRoundTrip();
        return 0;
    } catch (const Error &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return !unavailable && error.kind() == ErrorKind::Storage ? 77 : 1;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
