#include <nuski/core/json.h>

// Provide the names expected by helpers.h for Nuski versions with nested JSON types.
namespace nuski::core {
using JsonObject = JsonValue::Object;
using JsonArray = JsonValue::Array;
} // namespace nuski::core

#include "core/utf8.h"
#include "helpers.h"

namespace aeris::imports {
using Row = std::vector<std::string>;

struct CsvReader {
    std::vector<Row> rows;
    Row row;
    std::string field;
    bool quoted = false;
    bool closed = false;
    void finishField() {
        require(row.size() < 11, "Malformed CSV row.");
        row.push_back(std::move(field));
        field.clear();
        closed = false;
    }
    void finishRow() {
        if (row.empty() && field.empty() && !closed)
            return;
        finishField();
        rows.push_back(std::move(row));
        row.clear();
        require(rows.size() <= Importer::MaxEntries + 1, "Too many CSV accounts.");
    }
    void character(char c) {
        require(!closed || c == ',' || c == '\n' || c == '\r', "Malformed CSV quoting.");
        if (c == ',')
            finishField();
        else if (c == '\n')
            finishRow();
        else if (c == '\r')
            return;
        else if (c == '"') {
            require(field.empty(), "Malformed CSV quote.");
            quoted = true;
        } else
            field += c;
    }
    void parse(std::string_view s) {
        for (std::size_t i = 0; i < s.size(); ++i) {
            auto c = s.at(i);
            if (!quoted) {
                character(c);
                continue;
            }
            if (c != '"') {
                field += c;
                continue;
            }
            if (i + 1 < s.size() && s.at(i + 1) == '"') {
                field += '"';
                ++i;
            } else {
                quoted = false;
                closed = true;
            }
        }
        require(!quoted, "Unterminated CSV field.");
        finishRow();
    }
};
static void androidMetadata(const ImportResult &result, const Row &row, std::size_t previous) {
    if (row.size() != 9 || result.entries.size() == previous)
        return;
    // Android's exporter writes these three fields beyond its six-column header.
    const auto &entry = result.entries.back();
    require(row[6] == row[3] && row[7] == std::to_string(entry->period) &&
                row[8] == std::to_string(entry->digits),
            "Inconsistent Android CSV metadata.");
}

static void validateRow(const Row &row, bool ios) {
    const std::size_t expected = ios ? 11 : 6;
    require(row.size() == expected || (!ios && row.size() == 9), "Malformed CSV row.");
    require(row[2] == "login" || row[2] == "1", "Unsupported Bitwarden CSV item type.");
    if (ios)
        require(row[5].empty() && row[9].empty(), "Password-manager CSVs are outside this release.");
}

static void csvAccount(ImportResult &result, const Row &row, bool ios) {
    validateRow(row, ios);
    const auto &value = row[ios ? 10 : 5];
    auto previous = result.entries.size();
    if (value.find("://") != value.npos)
        uri(result, value);
    else
        append(result, "totp", row[3], ios ? row[8] : std::string{}, value, "SHA1", 6, 30);
    androidMetadata(result, row, previous);
}

ImportResult csv(ByteView data) {
    require(utf8::isValid(data), "CSV is not valid UTF-8.");
    CsvReader reader;
    reader.parse(utf8::stripBom(asStringView(data)));
    require(reader.rows.size() >= 2, "Empty CSV export.");
    const auto &header = reader.rows.front();
    const Row android{"folder", "favorite", "type", "name", "login_uri", "login_totp"};
    const Row ios{"folder",   "favorite",  "type",           "name",           "notes",     "fields",
                  "reprompt", "login_uri", "login_username", "login_password", "login_totp"};
    require(header == android || header == ios, "Unrecognized Bitwarden Authenticator CSV header.");
    ImportResult result;
    result.source = "Bitwarden Authenticator";
    const bool isIos = header == ios;
    for (std::size_t i = 1; i < reader.rows.size(); ++i)
        csvAccount(result, reader.rows[i], isIos);
    return result;
}
} // namespace aeris::imports
