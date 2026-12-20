#include "core/error.h"
#include "vault.h"
#include <fstream>
#include <nuski/core/fs.h>

namespace aeris {
namespace {
namespace fs = std::filesystem;

void check(bool ok, const char *message) {
    if (!ok)
        throw Error(message, ErrorKind::Storage);
}

bool staging(std::string_view name) {
    if (name.starts_with(".nuski-"))
        return true;
    if (name.starts_with('.'))
        name.remove_prefix(1);
    for (std::string_view prefix : {"vault.json.", "transaction.json."}) {
        if (name.starts_with(prefix) && name.size() == prefix.size() + 6)
            return name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789",
                                          prefix.size()) == name.npos;
    }
    return false;
}

void syncDirectory(const fs::path &directory) {
    check(nuski::core::fsyncDir(directory), "Unable to synchronize vault directory.");
}

void removeStaging(const fs::path &directory) {
    bool removed = false;
    for (const auto &entry : fs::directory_iterator(directory)) {
        if (!staging(entry.path().filename().string()))
            continue;
        const auto status = entry.symlink_status();
        if (!fs::is_regular_file(status) && !fs::is_symlink(status))
            continue;
        fs::remove(entry.path());
        removed = true;
    }
    if (removed)
        syncDirectory(directory);
}

void protect(const fs::path &path, fs::perms mode) {
#ifndef _WIN32
    std::error_code error;
    if (fs::status(path, error).permissions() == mode)
        return;
    fs::permissions(path, mode, fs::perm_options::replace, error);
    check(!error, "Unable to protect vault storage.");
#else
    (void)path;
    (void)mode;
#endif
}

bool existingFile(const fs::path &path) {
    std::error_code error;
    auto status = fs::symlink_status(path, error);
    if (status.type() == fs::file_type::not_found)
        return false;
    check(!error && fs::is_regular_file(status), "Invalid vault file.");
    return true;
}

void protectExistingFile(const fs::path &path) {
    // AtomicFile carries the existing destination mode across replacement.
    if (existingFile(path))
        protect(path, fs::perms::owner_read | fs::perms::owner_write);
}
} // namespace

DiskFiles::DiskFiles(fs::path directory) : directory_(std::move(directory)) {
    try {
        fs::create_directories(directory_);
        std::error_code ec;
        check(fs::is_directory(directory_, ec), "Invalid application data directory.");
        protect(directory_, fs::perms::owner_all);
        removeStaging(directory_);
        protectExistingFile(directory_ / "vault.json");
        protectExistingFile(directory_ / "transaction.json");
    } catch (const fs::filesystem_error &) {
        throw Error("Unable to prepare application data directory.", ErrorKind::Storage);
    }
}

Bytes DiskFiles::read(std::string_view name) {
    const auto path = directory_ / name;
    if (!existingFile(path))
        return {};
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    auto size = static_cast<std::streamoff>(file.tellg());
    check(size >= 0, "Unable to read encrypted vault.");
    check(size <= 32 * 1024 * 1024, "Stored vault exceeds supported size.");
    Bytes bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char *>(bytes.data()), size);
    check(file.good() && file.peek() == std::ifstream::traits_type::eof() && !file.bad(),
          "Unable to read encrypted vault.");
    return bytes;
}

void DiskFiles::write(std::string_view name, ByteView data) {
    auto path = directory_ / name;
    protectExistingFile(path);
    check(nuski::core::AtomicFile::write(path, asStringView(data), nullptr, true),
          "Unable to commit encrypted vault. Check free space and permissions.");
    protect(path, fs::perms::owner_read | fs::perms::owner_write);
}

void DiskFiles::remove(std::string_view name) {
    std::error_code error;
    bool removed = fs::remove(directory_ / name, error);
    check(!error, "Unable to remove application data. Retry deletion.");
    if (removed)
        syncDirectory(directory_);
}
} // namespace aeris
