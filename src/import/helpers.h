#pragma once
#include "importer.h"
#include <cstdint>
#include <nuski/core/json.h>
#include <string>
#include <string_view>
#include <vector>

namespace aeris::imports {

using JsonValue = nuski::core::JsonValue;
using JsonObject = nuski::core::JsonValue::Object;
using JsonArray = nuski::core::JsonValue::Array;

int defaultDigits(std::string_view type);
std::string string(const JsonObject &o, std::string_view field, std::string fallback = {});
std::int64_t number(const JsonObject &o, std::string_view field, std::int64_t fallback);
const JsonObject &object(const JsonValue &v);
const JsonArray &array(const JsonValue &v);
JsonValue json(ByteView data, std::size_t limit = Importer::MaxFile);
const Bytes &password(const ImportOptions &options);
void append(ImportResult &result, std::string type, std::string issuer, std::string account,
            std::string_view encoded, std::string algorithm, int digits, int period);
void uri(ImportResult &result, std::string_view text, std::string_view name = {});
ImportResult text(ByteView data);
ImportResult jsonImport(const JsonValue &doc, const ImportOptions &options);
ImportResult aegis(const JsonObject &o, const ImportOptions &options);
ImportResult twofas(const JsonObject &o, const ImportOptions &options);
ImportResult ente(const JsonObject &o, const ImportOptions &options);
ImportResult proton(const JsonObject &o, const ImportOptions &options);
ImportResult bitwarden(const JsonObject &o);
ImportResult csv(ByteView data);
ImportResult records(const JsonArray &a);
ImportResult andOtp(ByteView data, const ImportOptions &options);
ImportResult raivoZip(ByteView data, const ImportOptions &options);
std::vector<std::string> qr(ByteView data);
ImportResult google(const std::vector<std::string> &links);

} // namespace aeris::imports
