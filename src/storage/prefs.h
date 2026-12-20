#pragma once
#include <filesystem>
#include <string>

namespace aeris {

struct AppearancePrefs {
    std::string theme = "System";
    int layout = 0;
};

AppearancePrefs loadAppearancePrefs();
void saveAppearancePrefs(const AppearancePrefs &prefs);

// Test hooks for deterministic INI persistence without touching user config.
AppearancePrefs loadAppearancePrefsFromIni(const std::filesystem::path &path);
void saveAppearancePrefsToIni(const std::filesystem::path &path, const AppearancePrefs &prefs);

} // namespace aeris
