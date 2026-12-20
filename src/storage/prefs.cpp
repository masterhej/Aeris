#include "prefs.h"
#include "core/error.h"
#include "core/paths.h"
#include "core/utf8.h"
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <nuski/core/fs.h>
#include <sstream>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace aeris {
namespace {
namespace fs = std::filesystem;

void saved(bool ok) {
    if (!ok)
        throw Error("Unable to save appearance preferences.", ErrorKind::Storage);
}

AppearancePrefs normalized(AppearancePrefs prefs) {
    if (prefs.theme.empty() || prefs.theme.find_first_of("\r\n\0", 0, 3) != std::string::npos ||
        !utf8::isValid(prefs.theme))
        prefs.theme = "System";
    prefs.layout = std::clamp(prefs.layout, 0, 2);
    return prefs;
}

std::string readIni(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::error_code ec;
        if (!fs::exists(path, ec) && !ec)
            return {};
        throw Error("Unable to open appearance preferences.", ErrorKind::Storage);
    }
    std::ostringstream content;
    content << file.rdbuf();
    if (file.bad() || content.bad())
        throw Error("Unable to read appearance preferences.", ErrorKind::Storage);
    return content.str();
}

struct Ini {
    AppearancePrefs prefs;
    std::string other;
    std::size_t insertion = std::string::npos;
    bool appearance = false;

    bool setting(std::string_view line) {
        const auto pos = line.find('=');
        if (!appearance || pos == line.npos)
            return false;
        auto key = utf8::trimAscii(line.substr(0, pos));
        auto value = utf8::trimAscii(line.substr(pos + 1));
        if (key == "theme") {
            prefs.theme = value;
            return true;
        }
        if (key != "layout")
            return false;
        prefs.layout = 0;
        if (value.empty())
            return true;
        int n = 0;
        auto end = value.data() + value.size();
        auto parsed = std::from_chars(value.data(), end, n);
        prefs.layout = parsed.ec == std::errc{} && parsed.ptr == end ? n : 0;
        return true;
    }

    void append(std::string_view raw) {
        auto line = utf8::trimAscii(utf8::stripBom(raw));
        if (line.starts_with('[')) {
            appearance = line == "[appearance]";
            if (appearance)
                insertion = other.size() + raw.size();
        }
        if (!setting(line))
            other += raw;
    }

    explicit Ini(std::string_view input) {
        while (!input.empty()) {
            auto end = input.find('\n');
            auto count = end == input.npos ? input.size() : end + 1;
            append(input.substr(0, count));
            input.remove_prefix(count);
        }
    }

    std::string updated(const AppearancePrefs &p) {
        const std::string nl = other.find("\r\n") == other.npos ? "\n" : "\r\n";
        if (insertion == other.npos) {
            if (!other.empty() && other.back() != '\n')
                other += nl;
            other += "[appearance]" + nl;
            insertion = other.size();
        }
        if (other[insertion - 1] != '\n') {
            other.insert(insertion, nl);
            insertion += nl.size();
        }
        other.insert(insertion, "theme=" + p.theme + nl + "layout=" + std::to_string(p.layout) + nl);
        return std::move(other);
    }
};
} // namespace

AppearancePrefs loadAppearancePrefsFromIni(const fs::path &path) {
    try {
        return normalized(Ini(readIni(path)).prefs);
    } catch (const Error &) {
        return {};
    }
}

void saveAppearancePrefsToIni(const fs::path &path, const AppearancePrefs &prefs) {
    auto bytes = Ini(readIni(path)).updated(normalized(prefs));
    std::error_code ec;
    if (path.has_parent_path())
        fs::create_directories(path.parent_path(), ec);
    saved(!ec && nuski::core::AtomicFile::write(path, bytes, nullptr, true));
}

#ifdef __APPLE__
static CFStringRef domain() {
    return CFSTR("com.cyberfracture.aeris");
}

AppearancePrefs loadAppearancePrefs() {
    AppearancePrefs p;
    auto theme = CFPreferencesCopyAppValue(CFSTR("appearance.theme"), domain());
    if (theme) {
        char buffer[256]{};
        if (CFGetTypeID(theme) == CFStringGetTypeID() &&
            CFStringGetCString(static_cast<CFStringRef>(theme), buffer, sizeof(buffer),
                               kCFStringEncodingUTF8))
            p.theme = buffer;
        CFRelease(theme);
    }
    Boolean valid = false;
    auto value = CFPreferencesGetAppIntegerValue(CFSTR("appearance.layout"), domain(), &valid);
    if (valid)
        p.layout = static_cast<int>(std::clamp<CFIndex>(value, 0, 2));
    return normalized(p);
}

void saveAppearancePrefs(const AppearancePrefs &prefs) {
    auto p = normalized(prefs);
    auto theme = CFStringCreateWithCString(nullptr, p.theme.c_str(), kCFStringEncodingUTF8);
    saved(theme != nullptr);
    auto layout = CFNumberCreate(nullptr, kCFNumberIntType, &p.layout);
    if (!layout) {
        CFRelease(theme);
        throw Error("Unable to allocate appearance preferences.", ErrorKind::Storage);
    }
    CFPreferencesSetAppValue(CFSTR("appearance.theme"), theme, domain());
    CFPreferencesSetAppValue(CFSTR("appearance.layout"), layout, domain());
    CFRelease(layout);
    CFRelease(theme);
    saved(CFPreferencesAppSynchronize(domain()));
}

#elif defined(_WIN32)
static constexpr wchar_t AppearanceKey[] = L"Software\\CYBER FRACTURE\\aeris\\appearance";

AppearancePrefs loadAppearancePrefs() {
    AppearancePrefs p;
    wchar_t theme[256]{};
    DWORD size = sizeof(theme);
    if (RegGetValueW(HKEY_CURRENT_USER, AppearanceKey, L"theme", RRF_RT_REG_SZ, nullptr, theme, &size) ==
        ERROR_SUCCESS) {
        char utf8[1024]{};
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, theme, -1, utf8, sizeof(utf8), nullptr,
                                nullptr))
            p.theme = utf8;
    }
    std::int32_t layout = 0;
    size = sizeof(layout);
    if (RegGetValueW(HKEY_CURRENT_USER, AppearanceKey, L"layout", RRF_RT_REG_DWORD, nullptr, &layout,
                     &size) == ERROR_SUCCESS)
        p.layout = std::clamp<std::int32_t>(layout, 0, 2);
    return normalized(p);
}

void saveAppearancePrefs(const AppearancePrefs &prefs) {
    auto p = normalized(prefs);
    wchar_t theme[256]{};
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p.theme.c_str(), -1, theme, 256);
    saved(count > 0);
    HKEY key{};
    saved(RegCreateKeyExW(HKEY_CURRENT_USER, AppearanceKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key,
                          nullptr) == ERROR_SUCCESS);
    DWORD layout = static_cast<DWORD>(p.layout);
    auto first = RegSetValueExW(key, L"theme", 0, REG_SZ, reinterpret_cast<const BYTE *>(theme),
                                static_cast<DWORD>(count * sizeof(wchar_t)));
    auto second =
        RegSetValueExW(key, L"layout", 0, REG_DWORD, reinterpret_cast<const BYTE *>(&layout), sizeof(layout));
    RegCloseKey(key);
    saved(first == ERROR_SUCCESS && second == ERROR_SUCCESS);
}
#else
AppearancePrefs loadAppearancePrefs() {
    return loadAppearancePrefsFromIni(paths::configFilePath());
}

void saveAppearancePrefs(const AppearancePrefs &prefs) {
    saveAppearancePrefsToIni(paths::configFilePath(), prefs);
}
#endif
} // namespace aeris
