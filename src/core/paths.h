#pragma once
#include <filesystem>

namespace aeris::paths {

std::filesystem::path appDataDir();
std::filesystem::path configFilePath();
std::filesystem::path executableDir();
std::filesystem::path findBrandsPak(const std::filesystem::path &exeDir = {});

} // namespace aeris::paths
