#include "core/otp.h"
#include "import/importer.h"
#include "import/migration.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QtTest>
using namespace aeris;
class ImportTest final : public QObject {
    Q_OBJECT
  private slots:
    void fixtures_data();
    void fixtures();
    void limits();
    void numericBounds();
    void passwordAndFormat();
    void sourceUntouched();
    void migrationWireValid();
    void migrationWireMalformed();
};
static QByteArray readFixture(const QString &name) {
    QFile f(QString(FIXTURE_DIR) + "/" + name);
    if (!f.open(QIODevice::ReadOnly))
        qFatal("Missing synthetic fixture");
    return f.readAll();
}
void ImportTest::fixtures_data() {
    QTest::addColumn<QJsonObject>("spec");
    for (const auto &v : QJsonDocument::fromJson(readFixture("manifest.json")).array()) {
        auto o = v.toObject();
        QTest::newRow(qPrintable(o["name"].toString())) << o;
    }
}
static ImportOptions optionsFor(const QJsonObject &spec) {
    ImportOptions options;
    if (spec["password"].toBool())
        options.password = secret(QString::fromUtf8("synthetic päss🔐").toUtf8());
    if (spec["password"].isString())
        options.password = secret("wrong password");
    if (spec["hint"] == "current")
        options.hint = FormatHint::AndOtpCurrent;
    if (spec["hint"] == "legacy")
        options.hint = FormatHint::AndOtpLegacy;
    return options;
}
void ImportTest::fixtures() {
    QFETCH(QJsonObject, spec);
    QVector<ImportFile> files;
    for (const auto &name : spec["files"].toArray())
        files.append({readFixture(name.toString()), false});
    auto options = optionsFor(spec);
    if (spec["fail"].toBool()) {
        QVERIFY_THROWS_EXCEPTION(Error, Importer::parse(files, options));
        return;
    }
    auto result = Importer::parse(files, options);
    QCOMPARE(result.entries.size(), spec["count"].toInt(1));
    QCOMPARE(result.unsupported.size(), spec["unsupported"].toInt(0));
    QVERIFY(!result.source.isEmpty());
    QVERIFY(!OtpEngine::at(*result.entries.first(), 59).text.isEmpty());
    QCOMPARE(result.entries.first()->key->bytes(), QByteArray("12345678901234567890"));
}
void ImportTest::limits() {
    QVERIFY_THROWS_EXCEPTION(Error, Importer::parse({{QByteArray(Importer::MaxFile + 1, 'x'), false}}));
    QVERIFY_THROWS_EXCEPTION(Error, Importer::parse(QVector<ImportFile>(101)));
    auto o = QJsonDocument::fromJson(readFixture("ente-encrypted.json")).object();
    auto k = o["kdfParams"].toObject();
    k["memLimit"] = 2147483648.0;
    o["kdfParams"] = k;
    ImportOptions options;
    options.password = secret("pw");
    QVERIFY_THROWS_EXCEPTION(Error, Importer::parse({{QJsonDocument(o).toJson(), false}}, options));
}
void ImportTest::passwordAndFormat() {
    try {
        Importer::parse({{readFixture("aegis-encrypted.json"), false}});
        QFAIL("Expected password prompt");
    } catch (const Error &e) {
        QCOMPARE(e.kind(), ErrorKind::PasswordRequired);
    }
    try {
        Importer::parse({{readFixture("andotp-current.bin"), false}});
        QFAIL("Expected format prompt");
    } catch (const Error &e) {
        QCOMPARE(e.kind(), ErrorKind::Ambiguous);
    }
}
void ImportTest::numericBounds() {
    const QByteArray prefix = "otpauth://totp/test?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ&";
    for (const auto &parameter : {"digits=-4294967290", "period=-4294967266", "period=1099511627777"})
        QVERIFY_THROWS_EXCEPTION(Error, Importer::parse({{prefix + parameter, false}}));
}
void ImportTest::sourceUntouched() {
    QTemporaryDir directory;
    auto path = directory.filePath("export.txt");
    auto bytes = readFixture("links.txt");
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(bytes);
    f.close();
    QCOMPARE(Importer::read({path}).entries.size(), 1);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), bytes);
}
static QByteArray wireVarint(quint64 value) {
    QByteArray out;
    while (value > 0x7fULL) {
        out.append(char((value & 0x7fULL) | 0x80ULL));
        value >>= 7;
    }
    out.append(char(value));
    return out;
}
static QByteArray wireInt(quint32 field, quint64 value) { return wireVarint(quint64(field) << 3) + wireVarint(value); }
static QByteArray wireBytes(quint32 field, QByteArrayView data) {
    return wireVarint((quint64(field) << 3) | 2ULL) + wireVarint(quint64(data.size())) + data.toByteArray();
}
static QByteArray wireUnknownFields() {
    return wireInt(99, 123456789ULL) + wireVarint((100ULL << 3) | 1ULL) + QByteArray(8, '\x11') +
           wireBytes(101, "future") + wireVarint((102ULL << 3) | 5ULL) + QByteArray(4, '\x22');
}
static QByteArray migrationLink(const QByteArray &payload) {
    return "otpauth-migration://offline?data=" + QUrl::toPercentEncoding(QString::fromLatin1(payload.toBase64()));
}
void ImportTest::migrationWireValid() {
    const QByteArray rawSecret("\x00\x80\xff\x12\x34\x56\x78\x90\xab\xcd", 10);
    const QByteArray totp = wireBytes(1, rawSecret) + wireBytes(2, QByteArray("Étoile:alice@example.test")) +
                            wireBytes(3, QByteArray("Étoile")) + wireInt(4, 1) + wireInt(4, 2) + wireInt(5, 2) +
                            wireInt(6, 2) + wireUnknownFields();
    const QByteArray hotp = wireBytes(1, QByteArray("1234567890")) + wireBytes(2, "bob") + wireBytes(3, "Corp") +
                            wireInt(4, 3) + wireInt(5, 1) + wireInt(6, 1) + wireInt(7, 42);
    const qint32 negId = -123456789;
    const quint64 negIdWire = static_cast<quint64>(static_cast<qint64>(negId));
    const QByteArray part0 = wireBytes(1, totp) + wireBytes(1, hotp) + wireInt(2, 1) + wireInt(3, 2) + wireInt(4, 0) +
                             wireInt(5, negIdWire) + wireUnknownFields();
    const QByteArray part1 = wireBytes(1, totp) + wireInt(2, 1) + wireInt(3, 2) + wireInt(4, 1) + wireInt(5, negIdWire);

    const auto decoded = imports::parseMigrationBatch(part0);
    QCOMPARE(decoded.version, 1);
    QCOMPARE(decoded.size, 2);
    QCOMPARE(decoded.index, 0);
    QCOMPARE(decoded.id, negId);
    QCOMPARE(decoded.accounts.size(), 2);
    QCOMPARE(decoded.accounts[0].secret, rawSecret);
    QCOMPARE(decoded.accounts[0].name, QString::fromUtf8("Étoile:alice@example.test"));
    QCOMPARE(decoded.accounts[0].issuer, QString::fromUtf8("Étoile"));
    QCOMPARE(decoded.accounts[0].algorithm, 2);
    QCOMPARE(decoded.accounts[0].digits, 2);
    QCOMPARE(decoded.accounts[0].type, 2);
    QCOMPARE(decoded.accounts[1].type, 1);
    QCOMPARE(decoded.accounts[1].counter, 42);

    const auto imported = Importer::parse({{migrationLink(part1) + "\n" + migrationLink(part0), false}});
    QCOMPARE(imported.entries.size(), 2);
    QCOMPARE(imported.unsupported.size(), 1);
    QCOMPARE(imported.entries.first()->account, QString("alice@example.test"));
    QCOMPARE(imported.entries.first()->algorithm, QString("SHA256"));
    QCOMPARE(imported.entries.first()->digits, 8);
    QCOMPARE(imported.entries.first()->key->bytes(), rawSecret);
}
void ImportTest::migrationWireMalformed() {
    const QByteArray invalidUtf8("\xff\xfe", 2);
    const QByteArray truncatedUtf8("\xc3", 1);
    const QByteArray overlongVarint = wireVarint(2ULL << 3) + QByteArray(10, '\x80') + QByteArray(1, '\x00');
    const QByteArray hugeLength = wireVarint((1ULL << 3) | 2ULL) + wireVarint(0xffffffffULL) + QByteArray("ab");
    QByteArray tooManyAccounts;
    tooManyAccounts.reserve((Importer::MaxEntries + 1) * 2);
    for (int i = 0; i <= Importer::MaxEntries; ++i)
        tooManyAccounts.append("\x0a\x00", 2);

    const QVector<QByteArray> malformed{
        QByteArray("\x80", 1),                                               // truncated varint tag
        wireVarint(2ULL << 3) + QByteArray(9, '\x80'),                       // truncated varint value
        overlongVarint,                                                      // >10-byte varint
        wireVarint(2ULL << 3) + QByteArray(9, '\xff') + QByteArray(1, '\x02'), // 10th byte > 1 overflow
        wireVarint(0x100000008ULL) + wireVarint(1),                          // tag > uint32_t max
        wireVarint((1ULL << 3) | 2ULL) + wireVarint(5) + QByteArray("ab"),   // truncated length-delimited
        hugeLength,                                                          // huge length overflow guard
        wireVarint((10ULL << 3) | 5ULL) + QByteArray(2, '\x01'),             // truncated fixed32
        wireVarint((10ULL << 3) | 1ULL) + QByteArray(4, '\x01'),             // truncated fixed64
        QByteArray("\x00\x01", 2),                                           // field number 0 (varint)
        QByteArray("\x02\x00", 2),                                           // field number 0 (bytes)
        wireVarint((10ULL << 3) | 3ULL),                                     // deprecated SGROUP wire type
        wireVarint((10ULL << 3) | 4ULL),                                     // deprecated EGROUP wire type
        wireVarint((10ULL << 3) | 6ULL),                                     // invalid wire type 6
        wireVarint((10ULL << 3) | 7ULL),                                     // invalid wire type 7
        wireBytes(2, "bad-wire-type-for-version"),                           // wrong wire type on Batch.version
        wireBytes(1, wireInt(1, 7)),                                         // wrong wire type on Account.secret
        wireBytes(1, wireBytes(2, invalidUtf8)),                             // invalid UTF-8 in Account.name
        wireBytes(1, wireBytes(3, truncatedUtf8)),                           // truncated trailing UTF-8 in issuer
        wireBytes(1, QByteArray("\x12\x05\x61\x62", 4)),                     // truncated nested Account string
        tooManyAccounts,                                                     // > MaxEntries accounts
    };
    for (const auto &payload : malformed)
        QVERIFY_THROWS_EXCEPTION(Error, imports::parseMigrationBatch(payload));
}
QTEST_GUILESS_MAIN(ImportTest)
#include "test_import.moc"
