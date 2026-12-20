#include <nuski/core/json.h>

// Provide the names expected by helpers.h for Nuski versions with nested JSON types.
namespace nuski::core {
using JsonObject = JsonValue::Object;
using JsonArray = JsonValue::Array;
} // namespace nuski::core

#include "core/utf8.h"
#include "helpers.h"
#include <fstream>
#include <ranges>
#include <set>

namespace aeris {
namespace {
constexpr std::size_t MaxBatch = 64 * 1024 * 1024;

std::string_view trimmed(ByteView bytes) {
    return utf8::trimAscii(utf8::stripBom(utf8::trimAscii(asStringView(bytes))));
}

ImportResult one(ByteView bytes, const ImportOptions &options) {
    const auto data = trimmed(bytes);
    if (data.starts_with('{') || data.starts_with('['))
        return imports::jsonImport(imports::json(asBytes(data)), options);
    if (asStringView(bytes).starts_with("PK\x03\x04"))
        return imports::raivoZip(bytes, options);
    if (data.starts_with("otpauth://") || data.starts_with("steam://"))
        return imports::text(asBytes(data));
    if (data.starts_with("folder,") || data.starts_with("\"folder\""))
        return imports::csv(asBytes(data));
    require(!data.starts_with("-----BEGIN PGP"), "PGP-encrypted andOTP exports are outside this release.");
    return imports::andOtp(bytes, options);
}

void collectLinks(std::vector<std::string> &links, const ImportFile &file, bool single) {
    const auto raw = asStringView(file.data);
    if (file.image || raw.starts_with("\x89PNG") || raw.starts_with("\xff\xd8\xff")) {
        for (auto &link : imports::qr(file.data))
            links.push_back(std::move(link));
        return;
    }
    auto data = trimmed(file.data);
    constexpr std::string_view prefix = "otpauth-migration://";
    if (!utf8::equalsIgnoreCaseAscii(data.substr(0, prefix.size()), prefix)) {
        require(single, "Multiple files are supported only for Google migration batches.");
        return;
    }
    require(utf8::isValid(data), "Export is not valid UTF-8.");
    for (auto line : data | std::views::split('\n')) {
        auto link = utf8::trimAscii(std::string_view(line.begin(), line.end()));
        if (!link.empty()) {
            require(links.size() < 100, "Invalid migration batch size.");
            links.emplace_back(link);
        }
    }
}

[[noreturn]] void noSupportedAccounts(const ImportResult &result) {
    std::set<std::string_view> seen;
    std::string reasons;
    for (const auto &entry : result.unsupported) {
        if (!seen.insert(entry.reason).second)
            continue;
        if (!reasons.empty())
            reasons += "; ";
        reasons += entry.reason;
    }
    throw Error("The export contains no supported accounts. Existing accounts have been kept. " + reasons);
}

struct LoadedFiles {
    std::vector<ImportFile> files;
    ~LoadedFiles() {
        for (auto &file : files)
            wipe(file.data);
    }
};

void readFile(const std::filesystem::path &path, Bytes &data, std::size_t &total) {
    std::ifstream input(path, std::ios::in | std::ios::binary | std::ios::ate);
    require(input.is_open(), "Unable to open export file.");
    const std::streamoff size = input.tellg();
    require(size >= 0, "Unable to read export within limits.");
    require(size <= static_cast<std::streamoff>(Importer::MaxFile), "Export exceeds the 16 MiB limit.");
    total += static_cast<std::size_t>(size);
    require(total <= MaxBatch, "Selected files exceed 64 MiB.");
    data.resize(static_cast<std::size_t>(size));
    input.seekg(0);
    if (size)
        input.read(reinterpret_cast<char *>(data.data()), size);
    require(input.good() && input.peek() == std::char_traits<char>::eof() && !input.bad(),
            "Unable to read export within limits.");
}
} // namespace

ImportResult Importer::parse(std::span<const ImportFile> files, const ImportOptions &options) {
    require(!files.empty() && files.size() <= 100, "Select between 1 and 100 export files.");
    std::vector<std::string> links;
    std::size_t total = 0;
    for (const auto &file : files) {
        require(file.data.size() <= MaxFile, "Export exceeds the 16 MiB limit.");
        total += file.data.size();
        require(total <= MaxBatch, "Selected files exceed 64 MiB.");
        collectLinks(links, file, files.size() == 1);
    }
    auto result = links.empty() ? one(files.front().data, options) : imports::google(links);
    if (result.entries.empty())
        noSupportedAccounts(result);
    return result;
}

ImportResult Importer::read(const std::vector<std::filesystem::path> &paths, const ImportOptions &options) {
    require(paths.size() <= 100, "Too many export files.");
    LoadedFiles loaded;
    loaded.files.reserve(paths.size());
    std::size_t total = 0;
    for (const auto &path : paths)
        readFile(path, loaded.files.emplace_back().data, total);
    return parse(loaded.files, options);
}

ImportResult Importer::readPaths(const std::vector<std::string> &paths, const ImportOptions &options) {
    require(paths.size() <= 100, "Too many export files.");
    std::vector<std::filesystem::path> native;
    for (const auto &path : paths) {
        require(utf8::isValid(path) && path.find('\0') == path.npos, "Unable to open export file.");
        native.emplace_back(std::u8string(path.begin(), path.end()));
    }
    return read(native, options);
}
} // namespace aeris
