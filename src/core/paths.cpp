#include "paths.h"
#include "error.h"
#include <cstdint>
#include <cstdlib>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <shlobj.h>
#include <windows.h>
#else
#include <pwd.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

namespace aeris::paths {
namespace fs = std::filesystem;

#ifdef _WIN32
static fs::path localAppData() {
    PWSTR directory = nullptr;
    const auto result = SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &directory);
    const fs::path path = directory ? directory : L"";
    CoTaskMemFree(directory);
    if (SUCCEEDED(result) && !path.empty() && path.is_absolute())
        return path;
    if (const auto *value = _wgetenv(L"LOCALAPPDATA"); value && *value) {
        const fs::path fallback(value);
        if (fallback.is_absolute())
            return fallback;
    }
    throw Error("Unable to locate local application data.", ErrorKind::Storage);
}
#else
static fs::path environment(const char *name) {
    const char *value = std::getenv(name);
    return value ? value : "";
}

static fs::path homeDir() {
    if (auto path = environment("HOME"); !path.empty() && path.is_absolute())
        return path;
    struct passwd account{};
    struct passwd *result = nullptr;
    std::vector<char> buffer(16384);
    if (getpwuid_r(getuid(), &account, buffer.data(), buffer.size(), &result) != 0 || !result ||
        !account.pw_dir || !*account.pw_dir)
        throw Error("Unable to locate the home directory.", ErrorKind::Storage);
    return account.pw_dir;
}
#endif

fs::path appDataDir() {
#ifdef _WIN32
    const auto root = localAppData();
#elif defined(__APPLE__)
    const auto root = homeDir() / "Library" / "Application Support";
#else
    auto root = environment("XDG_DATA_HOME");
    if (root.empty() || !root.is_absolute())
        root = homeDir() / ".local" / "share";
#endif
    return root / "CYBER FRACTURE" / "aeris";
}

fs::path configFilePath() {
#ifdef _WIN32
    return localAppData() / "CYBER FRACTURE" / "aeris.conf";
#elif defined(__APPLE__)
    return homeDir() / "Library" / "Preferences" / "com.cyberfracture.aeris.plist";
#else
    auto root = environment("XDG_CONFIG_HOME");
    if (root.empty() || !root.is_absolute())
        root = homeDir() / ".config";
    return root / "CYBER FRACTURE" / "aeris.conf";
#endif
}

fs::path executableDir() {
#ifdef _WIN32
    std::wstring name(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size()));
    if (length == 0 || length >= name.size())
        throw Error("Unable to locate the executable.", ErrorKind::Storage);
    name.resize(length);
    return fs::path(name).parent_path();
#elif defined(__APPLE__)
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::vector<char> name(size);
    if (_NSGetExecutablePath(name.data(), &size) != 0)
        throw Error("Unable to locate the executable.", ErrorKind::Storage);
    return fs::canonical(name.data()).parent_path();
#else
    return fs::read_symlink("/proc/self/exe").parent_path();
#endif
}

fs::path findBrandsPak(const fs::path &exeDir) {
#ifdef _WIN32
    const auto *value = _wgetenv(L"AERIS_BRANDS_PAK");
    const fs::path overridePath = value ? value : L"";
#else
    const auto overridePath = environment("AERIS_BRANDS_PAK");
#endif
    std::error_code error;
    if (!overridePath.empty() && fs::is_regular_file(overridePath, error))
        return overridePath;

    const auto dir = exeDir.empty() ? executableDir() : exeDir;
    const fs::path candidates[] = {
        (dir / ".." / "share" / "aeris" / "brands.pak").lexically_normal(),
        dir / "brands.pak",
#ifdef __APPLE__
        (dir / ".." / "Resources" / "brands.pak").lexically_normal(),
#endif
#ifdef AERIS_BUILD_BRANDS_PAK
        AERIS_BUILD_BRANDS_PAK,
#endif
    };
    for (const auto &candidate : candidates) {
        if (fs::is_regular_file(candidate, error))
            return candidate;
    }
    return {};
}

} // namespace aeris::paths
