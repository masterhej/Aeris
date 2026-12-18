#include "migration.h"
#include "core/error.h"
#include "importer.h"
#include <QStringDecoder>
#include <cstddef>
namespace aeris::imports {
namespace {
constexpr const char *Malformed = "Malformed Google migration payload.";

struct WireReader {
    const uint8_t *pos = nullptr;
    const uint8_t *end = nullptr;
    bool eof() const { return pos == end; }
    uint64_t remaining() const { return static_cast<uint64_t>(end - pos); }
};

struct WireTag {
    uint32_t field = 0;
    uint32_t wire = 0;
};

WireReader makeReader(QByteArrayView data) {
    const auto *base = reinterpret_cast<const uint8_t *>(data.data());
    return {base, base + data.size()};
}

uint64_t readVarint(WireReader &r) {
    uint64_t value = 0;
    for (unsigned shift = 0; shift < 64; shift += 7) {
        require(!r.eof(), Malformed);
        const uint8_t byte = *r.pos++;
        if (shift == 63)
            require(byte <= 1u, Malformed);
        value |= static_cast<uint64_t>(byte & 0x7fu) << shift;
        if ((byte & 0x80u) == 0)
            return value;
    }
    throw Error(Malformed);
}

QByteArrayView readBytes(WireReader &r) {
    const uint64_t length = readVarint(r);
    require(length <= r.remaining(), Malformed);
    const auto *start = reinterpret_cast<const char *>(r.pos);
    r.pos += static_cast<ptrdiff_t>(length);
    return QByteArrayView(start, static_cast<qsizetype>(length));
}

QString readUtf8(WireReader &r) {
    const auto slice = readBytes(r);
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    auto text = QString(decoder(slice));
    require(!decoder.hasError(), Malformed);
    return text;
}

WireTag readTag(WireReader &r) {
    const uint64_t raw = readVarint(r);
    require(raw <= 0xffffffffULL, Malformed);
    const auto tag = static_cast<uint32_t>(raw);
    const uint32_t field = tag >> 3;
    require(field != 0, Malformed);
    return {field, tag & 7u};
}

void skipField(WireReader &r, uint32_t wireType) {
    switch (wireType) {
    case 0:
        readVarint(r);
        return;
    case 1:
        require(r.remaining() >= 8, Malformed);
        r.pos += 8;
        return;
    case 2:
        readBytes(r);
        return;
    case 5:
        require(r.remaining() >= 4, Malformed);
        r.pos += 4;
        return;
    default:
        throw Error(Malformed);
    }
}

void applyAccountBytes(MigrationAccount &a, WireReader &r, uint32_t field, uint32_t wire) {
    require(wire == 2, Malformed);
    if (field == 1)
        a.secret = readBytes(r).toByteArray();
    else if (field == 2)
        a.name = readUtf8(r);
    else
        a.issuer = readUtf8(r);
}

void applyAccountVarint(MigrationAccount &a, WireReader &r, uint32_t field, uint32_t wire) {
    require(wire == 0, Malformed);
    const uint64_t value = readVarint(r);
    if (field == 4)
        a.algorithm = static_cast<int32_t>(value);
    else if (field == 5)
        a.digits = static_cast<int32_t>(value);
    else if (field == 6)
        a.type = static_cast<int32_t>(value);
    else
        a.counter = static_cast<int64_t>(value);
}

MigrationAccount parseAccount(QByteArrayView data) {
    auto r = makeReader(data);
    MigrationAccount a;
    while (!r.eof()) {
        const auto [field, wire] = readTag(r);
        if (field >= 1 && field <= 3)
            applyAccountBytes(a, r, field, wire);
        else if (field >= 4 && field <= 7)
            applyAccountVarint(a, r, field, wire);
        else
            skipField(r, wire);
    }
    return a;
}

void applyBatchInt(MigrationBatch &b, WireReader &r, uint32_t field, uint32_t wire) {
    require(wire == 0, Malformed);
    const auto value = static_cast<int32_t>(readVarint(r));
    if (field == 2)
        b.version = value;
    else if (field == 3)
        b.size = value;
    else if (field == 4)
        b.index = value;
    else
        b.id = value;
}
} // namespace

MigrationBatch parseMigrationBatch(QByteArrayView data) {
    auto r = makeReader(data);
    MigrationBatch b;
    while (!r.eof()) {
        const auto [field, wire] = readTag(r);
        if (field == 1) {
            require(wire == 2, Malformed);
            require(b.accounts.size() < Importer::MaxEntries, "Too many accounts.");
            b.accounts.append(parseAccount(readBytes(r)));
        } else if (field >= 2 && field <= 5) {
            applyBatchInt(b, r, field, wire);
        } else {
            skipField(r, wire);
        }
    }
    return b;
}
} // namespace aeris::imports
