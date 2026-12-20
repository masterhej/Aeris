#include "brands.h"
#include "core/crypto.h"
#include "core/paths.h"
#include "core/utf8.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <list>
#include <nuski/core/unicode_norm.h>
#include <unordered_set>
#include <zip.h>

namespace aeris {
using nuski::core::JsonValue;
using nuski::gfx::Image;

std::string normalizedBrandName(std::string_view name) {
    if (!utf8::isValid(name))
        return {};
    auto folded = nuski::core::caseFold(name);
    std::string key;
    char32_t cp;
    std::size_t offset = 0;
    while (utf8::nextCodePoint(folded, offset, cp)) {
        if (cp != '_' && cp != '-' && !utf8::isUnicodeWhitespace(cp))
            utf8::appendCodePoint(key, cp);
    }
    return key;
}

void BrandCatalog::add(std::string_view name, const std::string &id) {
    const auto key = normalizedBrandName(name);
    if (key.empty())
        return;
    auto [it, inserted] = names_.try_emplace(key, id);
    if (!inserted && it->second != id)
        it->second.clear();
}

static const JsonValue &field(const JsonValue &value, const char *key) {
    static const JsonValue missing;
    auto object = value.getIf<JsonValue::Object>();
    if (!object)
        return missing;
    auto it = object->find(key);
    return it == object->end() ? missing : it->second;
}

BrandCatalog::BrandCatalog(const JsonValue::Array &icons) {
    for (const auto &icon : icons) {
        auto id = field(icon, "id").getIf<std::string>();
        if (!id || id->empty())
            continue;
        add(*id, *id);
        if (auto name = field(icon, "name").getIf<std::string>())
            add(*name, *id);
        auto aliases = field(icon, "aliases").getIf<JsonValue::Array>();
        if (!aliases)
            continue;
        for (const auto &alias : *aliases)
            if (auto text = alias.getIf<std::string>())
                add(*text, *id);
    }
}

std::string BrandCatalog::match(std::string_view issuer) const {
    auto it = names_.find(normalizedBrandName(issuer));
    return it == names_.end() ? std::string{} : it->second;
}

struct BrandStore::Data {
    std::unique_ptr<zip_t, decltype(&zip_discard)> archive{nullptr, zip_discard};
    std::unordered_map<std::string, zip_uint64_t> indices;
    BrandCatalog catalog;
    std::unordered_set<std::string> missing;
    using Cache = std::list<std::pair<std::string, BrandImage>>;
    Cache recent;
    std::unordered_map<std::string, Cache::iterator> lookup;
    std::size_t bytes = 0;
    Bytes read(const std::string &name, std::size_t limit) const;
    void insert(const std::string &key, BrandImage image);
};

Bytes BrandStore::Data::read(const std::string &name, std::size_t limit) const {
    auto it = indices.find(name);
    if (it == indices.end())
        return {};
    zip_stat_t stat{};
    if (zip_stat_index(archive.get(), it->second, 0, &stat) != 0 || !stat.size || stat.size > limit)
        return {};
    std::unique_ptr<zip_file_t, decltype(&zip_fclose)> file(zip_fopen_index(archive.get(), it->second, 0),
                                                            zip_fclose);
    Bytes bytes(stat.size);
    if (!file || zip_fread(file.get(), bytes.data(), stat.size) != static_cast<zip_int64_t>(stat.size))
        return {};
    return bytes;
}

BrandStore::BrandStore(const std::filesystem::path &path) : data_(std::make_unique<Data>()) {
    auto &d = *data_;
    const auto name = path.u8string();
    d.archive.reset(zip_open(reinterpret_cast<const char *>(name.c_str()), ZIP_RDONLY, nullptr));
    if (!d.archive)
        return;
    auto count = zip_get_num_entries(d.archive.get(), 0);
    for (zip_int64_t i = 0; i < count; ++i) {
        if (auto member = zip_get_name(d.archive.get(), i, 0))
            d.indices.emplace(member, i);
    }
    auto bytes = d.read("catalog.json", 4 * 1024 * 1024);
    auto json = JsonValue::parse(asStringView(bytes));
    if (!json)
        return;
    if (auto rows = field(*json, "icons").getIf<JsonValue::Array>())
        d.catalog = BrandCatalog(*rows);
}

BrandStore::~BrandStore() = default;

std::string BrandStore::match(std::string_view issuer) const {
    return data_->catalog.match(issuer);
}

std::size_t BrandStore::cachedBytes() const {
    return data_->bytes;
}

void BrandStore::Data::insert(const std::string &key, BrandImage image) {
    bytes += image->pixels.size();
    recent.emplace_front(key, std::move(image));
    lookup.emplace(key, recent.begin());
    while (bytes > capacity) {
        bytes -= recent.back().second->pixels.size();
        lookup.erase(recent.back().first);
        recent.pop_back();
    }
}

// Integrate each destination pixel over the source in premultiplied space.
// Integer boundaries are measured in units of 1/outputSize of a source pixel.
struct Footprint {
    unsigned start, end, unit;
    unsigned overlap(unsigned i) const {
        return std::min(end, (i + 1) * unit) - std::max(start, i * unit);
    }
};

static void sample(const Image &src, Footprint x, Footprint y, std::uint8_t *out) {
    std::array<std::uint64_t, 3> rgb{};
    std::uint64_t alpha = 0;
    for (unsigned sy = y.start / y.unit; sy * y.unit < y.end; ++sy) {
        for (unsigned sx = x.start / x.unit; sx * x.unit < x.end; ++sx) {
            const auto *p = &src.pixels[(sy * src.width + sx) * 4];
            std::uint64_t a = p[3] * x.overlap(sx) * y.overlap(sy);
            alpha += a;
            for (int c = 0; c < 3; ++c)
                rgb[c] += p[c] * a;
        }
    }
    const auto area = src.width * src.height;
    out[3] = std::uint8_t((alpha + area / 2) / area);
    if (alpha)
        for (int c = 0; c < 3; ++c)
            out[c] = std::uint8_t((rgb[c] + alpha / 2) / alpha);
}

static Image resize(const Image &src, unsigned pixels) {
    double scale = double(pixels) / std::max(src.width, src.height);
    unsigned w = std::max(1L, std::lround(src.width * scale));
    unsigned h = std::max(1L, std::lround(src.height * scale));
    Image dest{w, h, Bytes(4 * w * h)};
    for (unsigned y = 0; y < h; ++y) {
        for (unsigned x = 0; x < w; ++x)
            sample(src, {x * src.width, (x + 1) * src.width, w}, {y * src.height, (y + 1) * src.height, h},
                   &dest.pixels[(y * w + x) * 4]);
    }
    return dest;
}

static bool safeId(std::string_view id) {
    constexpr std::string_view allowed = "abcdefghijklmnopqrstuvwxyz0123456789-";
    return !id.empty() && id.size() <= 256 && id.front() != '-' && id.find_first_not_of(allowed) == id.npos;
}

static std::optional<Image> decode(ByteView bytes) {
    // Reject over-sized IHDR dimensions before the decoder allocates a surface.
    if (bytes.size() < 26)
        return {};
    for (int i : {16, 20}) {
        if (bytes[i] || bytes[i + 1] || bytes[i + 2] || bytes[i + 3] == 0 || bytes[i + 3] > 128)
            return {};
    }
    return nuski::gfx::decodePng(bytes);
}

BrandImage BrandStore::image(std::string_view id, int size, double scale) {
    if (!safeId(id) || size <= 0 || !std::isfinite(scale) || scale <= 0)
        return {};
    const auto px = std::lround(std::min(1024., size * scale));
    auto &d = *data_;
    const std::string name(id);
    if (!px || d.missing.contains(name))
        return {};
    const auto key = name + ":" + std::to_string(px);
    if (auto it = d.lookup.find(key); it != d.lookup.end()) {
        d.recent.splice(d.recent.begin(), d.recent, it->second);
        return it->second->second;
    }
    auto src = decode(d.read(name + ".png", 256 * 1024));
    if (!src) {
        if (d.missing.size() < 4096)
            d.missing.insert(name);
        return {};
    }
    auto result = std::make_shared<Image>(resize(*src, px));
    d.insert(key, result);
    return result;
}

static BrandStore &store() {
    static BrandStore cache(paths::findBrandsPak());
    return cache;
}

std::string brandIdentifier(std::string_view issuer, bool steam) {
    if (steam)
        return store().match("steam");
    if (!utf8::isValid(issuer))
        return {};
    return store().match(issuer);
}

BrandImage brandImage(std::string_view id, int size, double scale) {
    return store().image(id, size, scale);
}
} // namespace aeris
