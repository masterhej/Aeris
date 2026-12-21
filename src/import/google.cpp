#include "core/utf8.h"
#include "helpers.h"
#include "migration.h"
#include <ZXing/ReadBarcode.h>
#include <ZXing/ReaderOptions.h>
#if __has_include(<ZXing/Barcode.h>)
#include <ZXing/Barcode.h>
#else
#include <ZXing/Result.h>
#endif
#include <map>
#include <nuski/core/url.h>
#include <nuski/gfx/image.h>
#include <ranges>

namespace aeris::imports {
namespace {
using nuski::core::Url;

struct ImageLimits {
    unsigned maxDimension;
    std::uint64_t maxPixels;

    constexpr bool accepts(unsigned width, unsigned height) const {
        return width && height && width <= maxDimension && height <= maxDimension &&
               std::uint64_t(width) * height <= maxPixels;
    }
};

constexpr ImageLimits pngLimits{32'768, 25'000'000};
constexpr ImageLimits jpegLimits{16'384, 16'777'216};
static_assert(pngLimits.accepts(5000, 5000) && !pngLimits.accepts(5001, 5001));
static_assert(jpegLimits.accepts(4096, 4096) && !jpegLimits.accepts(4097, 4097));

nuski::gfx::Image screenshot(ByteView data) {
    const auto magic = asStringView(data);
    const bool png = magic.starts_with("\x89PNG");
    require(png || magic.starts_with("\xff\xd8\xff"), "Only PNG/JPEG migration screenshots are supported.");
    // Nuski checks PNG (25 MP) and JPEG (16 MP) before allocation. Recheck the
    // decoded dimensions and RGBA layout before adding the grayscale scan buffer.
    auto image = png ? nuski::gfx::decodePng(data) : nuski::gfx::decodeJpeg(data);
    require(image.has_value(), "Unable to decode image.");
    const auto limits = png ? pngLimits : jpegLimits;
    require(limits.accepts(image->width, image->height), "Invalid image dimensions.");
    const auto count = std::uint64_t(image->width) * image->height;
    require(image->pixels.size() == count * 4 && image->pixels.size() + count <= 128 * 1024 * 1024,
            "Unable to decode image.");
    return std::move(*image);
}

std::uint8_t luminance(const std::uint8_t *rgba) {
    const int alpha = rgba[3];
    const auto white = [alpha](int channel) { return (channel * alpha + 255 * (255 - alpha) + 127) / 255; };
    return static_cast<std::uint8_t>((11 * white(rgba[0]) + 16 * white(rgba[1]) + 5 * white(rgba[2])) / 32);
}

std::string payload(const Url &url) {
    // Decode a field at a time, keeping literal '+' in the Base64 data.
    constexpr auto error = "Migration link must contain one payload.";
    require(url.query.has_value(), error);
    std::optional<std::string> data;
    for (auto part : *url.query | std::views::split('&')) {
        std::string_view item(part.begin(), part.end());
        auto equals = item.find('=');
        auto key = Url::percentDecode(item.substr(0, equals));
        if (key != "data")
            continue;
        require(!data && equals != item.npos, error);
        data = Url::percentDecode(item.substr(equals + 1));
    }
    require(data.has_value(), error);
    return std::move(*data);
}

MigrationBatch batch(std::string_view link) {
    auto url = Url::parse(link);
    require(url && utf8::equalsIgnoreCaseAscii(url->scheme, "otpauth-migration") &&
                utf8::equalsIgnoreCaseAscii(url->host, "offline"),
            "Malformed Google migration link.");
    auto bytes = crypto::base64(payload(*url));
    require(bytes.size() <= 1024 * 1024, "Migration payload exceeds supported size.");
    auto b = parseMigrationBatch(bytes);
    require(b.version == 1, "Unsupported Google migration version.");
    require(b.size >= 1 && b.size <= 100 && b.index >= 0 && b.index < b.size,
            "Invalid Google batch metadata.");
    return b;
}

void googleEntry(ImportResult &r, MigrationAccount &a) {
    auto &label = a.name;
    const auto &issuer = a.issuer;
    if (a.type != 2) {
        r.unsupported.push_back(
            {issuer + " / " + label, a.type == 1 ? "HOTP (counter-based)" : "Unsupported Google token type"});
        return;
    }
    require(a.algorithm >= 1 && a.algorithm <= 3, "Unsupported algorithm in Google account.");
    require(a.digits == 1 || a.digits == 2, "Unsupported digits in Google account.");
    if (!issuer.empty() && label.starts_with(issuer + ':'))
        label.erase(0, issuer.size() + 1);
    constexpr const char *algorithms[]{"SHA1", "SHA256", "SHA512"};
    r.entries.push_back(std::make_shared<Entry>(issuer, std::move(label), std::move(a.secret),
                                                algorithms[a.algorithm - 1], a.digits == 1 ? 6 : 8, 30));
}
} // namespace

std::vector<std::string> qr(ByteView data) {
    auto image = screenshot(data);
    Bytes gray(image.pixels.size() / 4);
    for (std::size_t i = 0; i < gray.size(); ++i)
        gray[i] = luminance(image.pixels.data() + 4 * i);
    ZXing::ImageView view{gray.data(), int(image.width), int(image.height), ZXing::ImageFormat::Lum};
    ZXing::ReaderOptions options;
    options.setFormats(ZXing::BarcodeFormat::QRCode).setTryHarder(true);
    std::vector<std::string> links;
    for (const auto &result : ZXing::ReadBarcodes(view, options)) {
        require(result.isValid(), "Unreadable QR code.");
        auto value = result.text();
        require(utf8::isValid(value) && value.starts_with("otpauth-migration://"),
                "Only Google migration QR codes can be imported. Enrollment QR codes are not supported.");
        links.push_back(std::move(value));
    }
    require(!links.empty(), "No Google migration QR code found.");
    return links;
}

ImportResult google(const std::vector<std::string> &links) {
    require(!links.empty() && links.size() <= 100, "Invalid migration batch size.");
    std::map<int, MigrationBatch> batches;
    std::size_t accounts = 0;
    for (const auto &link : links) {
        auto b = batch(link);
        if (!batches.empty()) {
            const auto &first = batches.begin()->second;
            require(b.id == first.id && b.size == first.size, "Select only parts of the same Google export.");
        }
        accounts += b.accounts.size();
        require(accounts <= Importer::MaxEntries, "Too many accounts.");
        require(batches.emplace(b.index, std::move(b)).second, "Duplicate Google export part.");
    }
    require(batches.size() == static_cast<std::size_t>(batches.begin()->second.size),
            "Incomplete Google export. Select every part together.");
    ImportResult r;
    r.source = "Google Authenticator";
    for (auto &[index, b] : batches)
        for (auto &a : b.accounts)
            googleEntry(r, a);
    return r;
}
} // namespace aeris::imports
