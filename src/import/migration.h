#pragma once
#include <QByteArray>
#include <QByteArrayView>
#include <QString>
#include <QVector>
#include <cstdint>
namespace aeris::imports {
// Wire fields independently transcribed for Google Authenticator migration interoperability.
struct MigrationAccount {
    QByteArray secret;
    QString name;
    QString issuer;
    int32_t algorithm = 0;
    int32_t digits = 0;
    int32_t type = 0;
    int64_t counter = 0;
};
struct MigrationBatch {
    QVector<MigrationAccount> accounts;
    int32_t version = 0;
    int32_t size = 0;
    int32_t index = 0;
    int32_t id = 0;
};
MigrationBatch parseMigrationBatch(QByteArrayView data);
} // namespace aeris::imports
