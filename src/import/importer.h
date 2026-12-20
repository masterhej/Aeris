#pragma once
#include "core/entry.h"
#include "core/error.h"
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace aeris {

struct Unsupported {
    std::string label;
    std::string reason;
};

struct ImportResult {
    Entries entries;
    std::string source;
    std::vector<Unsupported> unsupported;
};

enum class FormatHint { Auto, AndOtpCurrent, AndOtpLegacy };

struct ImportOptions {
    SecretPtr password;
    FormatHint hint = FormatHint::Auto;
};

struct ImportFile {
    Bytes data;
    bool image = false;
};

class Importer final {
  public:
    static constexpr std::size_t MaxFile = 16 * 1024 * 1024;
    static constexpr std::size_t MaxEntries = 10000;
    static ImportResult parse(std::span<const ImportFile> files, const ImportOptions &options = {});
    static ImportResult read(const std::vector<std::filesystem::path> &paths,
                             const ImportOptions &options = {});
    static ImportResult readPaths(const std::vector<std::string> &paths,
                                  const ImportOptions &options = {});
};

} // namespace aeris
