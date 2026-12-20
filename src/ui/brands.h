#pragma once
#include <filesystem>
#include <memory>
#include <nuski/core/json.h>
#include <nuski/gfx/image.h>
#include <unordered_map>

namespace aeris {
std::string normalizedBrandName(std::string_view name);

class BrandCatalog {
  public:
    explicit BrandCatalog(const nuski::core::JsonValue::Array &icons = {});
    std::string match(std::string_view issuer) const;

  private:
    void add(std::string_view name, const std::string &id);
    std::unordered_map<std::string, std::string> names_;
};

using BrandImage = std::shared_ptr<const nuski::gfx::Image>;

// UI-thread cache. A caller may hold a decoded image across eviction.
class BrandStore {
  public:
    explicit BrandStore(const std::filesystem::path &path);
    ~BrandStore();
    std::string match(std::string_view issuer) const;
    BrandImage image(std::string_view id, int size, double scale);
    std::size_t cachedBytes() const;
    static constexpr std::size_t capacity = 8 * 1024 * 1024;

  private:
    struct Data;
    std::unique_ptr<Data> data_;
};

std::string brandIdentifier(std::string_view issuer, bool steam = false);
BrandImage brandImage(std::string_view id, int size, double scale);
} // namespace aeris
