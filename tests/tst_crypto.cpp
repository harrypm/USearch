// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Encrypted index (KeePass-style) and the forget-on-restart privacy mode.
#include "testutil.h"

#include "core/crypto.h"
#include "core/database.h"
#include "core/indexmanager.h"
#include "core/scanner.h"
#include "monocypher.h"

#include <QElapsedTimer>
#include <QStandardPaths>
#include <QTemporaryDir>

using namespace us;
using namespace testutil;

static const KdfParams kFast{1024, 1, 1}; // keep tests quick; the real default is 128 MiB x 4

class TestCrypto : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    // RFC 9106 section 5.3 test vector: proves the vendored Argon2id is correct.
    void argon2idRfc9106()
    {
        uint8_t pass[32], salt[16], secret[8], ad[12], tag[32];
        std::memset(pass, 0x01, 32);
        std::memset(salt, 0x02, 16);
        std::memset(secret, 0x03, 8);
        std::memset(ad, 0x04, 12);
        std::vector<uint8_t> work(32 * 1024);
        crypto_argon2_config cfg{CRYPTO_ARGON2_ID, 32, 3, 4};
        crypto_argon2_inputs in{pass, salt, 32, 16};
        crypto_argon2_extras ex{secret, ad, 8, 12};
        crypto_argon2(tag, 32, work.data(), cfg, in, ex);
        const QByteArray want = QByteArray::fromHex(
            "0d640df58d78766c08c037a34a8b53c9d01ef0452d75b65eb52520e96b01e659");
        QCOMPARE(QByteArray(reinterpret_cast<const char *>(tag), 32), want);
    }

    void defaultKdfCost()
    {
        QElapsedTimer t;
        t.start();
        auto k = deriveNewMasterKey("correct horse", {});
        qInfo("Argon2id 128 MiB x 4 passes: %lld ms", t.elapsed());
        QVERIFY(k);
        QCOMPARE(k->kdf.memKiB, 128u * 1024);
    }

    // Strength presets: the settings are stored in the file, so unlocking never
    // needs to know which preset was used.
    void strengthPresets()
    {
        QCOMPARE(kdfPreset(KdfStrength::Standard).memKiB, 128u * 1024);
        QCOMPARE(kdfPreset(KdfStrength::Fast).memKiB, 32u * 1024);
        QCOMPARE(kdfPreset(KdfStrength::Strong).memKiB, 512u * 1024);
        QVERIFY(kdfPreset(KdfStrength::Fast).passes < kdfPreset(KdfStrength::Standard).passes);
        QVERIFY(kdfPreset(KdfStrength::Strong).passes > kdfPreset(KdfStrength::Standard).passes);
        for (KdfStrength st : {KdfStrength::Fast, KdfStrength::Standard, KdfStrength::Strong})
            QCOMPARE(kdfStrengthOf(kdfPreset(st)), st);
        QCOMPARE(kdfStrengthOf(kFast), KdfStrength::Standard); // not a preset

        QTemporaryDir tmp;
        for (KdfStrength st : {KdfStrength::Fast, KdfStrength::Strong}) {
            const QString file = tmp.path() + QStringLiteral("/s%1.usdb").arg(int(st));
            QElapsedTimer t;
            t.start();
            auto key = deriveNewMasterKey("pw", {}, kdfPreset(st));
            qInfo("Argon2id %u MiB x %u passes: %lld ms", key->kdf.memKiB / 1024, key->kdf.passes, t.elapsed());
            QFile f(file);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(encryptBlob(QByteArray("strength"), *key));
            f.close();
            QString err;
            auto again = deriveMasterKey("pw", {}, file, &err); // settings read from the header
            QVERIFY2(again, qPrintable(err));
            QCOMPARE(kdfStrengthOf(again->kdf), st);
            QVERIFY(verifyMasterKey(file, *again));
            auto wrong = deriveMasterKey("Pw", {}, file, &err);
            QVERIFY(wrong && !verifyMasterKey(file, *wrong));
        }
    }

    void roundTripAndTamper()
    {
        auto key = deriveNewMasterKey("pw", {}, kFast);
        for (int size : {0, 1, 1000, (1 << 20), (1 << 20) + 1, 3 * (1 << 20) + 12345}) {
            QByteArray plain(size, '\0');
            for (int i = 0; i < size; ++i)
                plain[i] = char(i * 7 + 3);
            const QByteArray enc = encryptBlob(plain, *key);
            QByteArray back;
            QString err;
            QVERIFY2(decryptBlob(enc, *key, &back, &err), qPrintable(err));
            QCOMPARE(back, plain);
            // Same data, new nonce: never the same ciphertext twice.
            QVERIFY(encryptBlob(plain, *key) != enc);
            if (size == 0)
                continue;
            QByteArray bad = enc;
            bad[88 + size / 2] = char(bad[88 + size / 2] ^ 1); // flip one ciphertext bit
            QVERIFY(!decryptBlob(bad, *key, &back, &err));
            QByteArray hdr = enc;
            hdr[12] = char(hdr[12] ^ 1); // KDF field in the header
            QVERIFY(!decryptBlob(hdr, *key, &back, &err));
            if (size > (1 << 20)) {
                // Drop the last chunk and fix the size: the "last chunk" mark catches it.
                QByteArray cut = enc.left(88 + (1 << 20) + 16);
                QVERIFY(!decryptBlob(cut, *key, &back, &err));
            }
        }
    }

    void passwordAndKeyFile()
    {
        QTemporaryDir tmp;
        const QString file = tmp.path() + QStringLiteral("/blob.usdb");
        const QByteArray kf = randomKeyFileData();
        auto key = deriveNewMasterKey("secret", kf, kFast);
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(encryptBlob(QByteArray("hello index"), *key));
        f.close();
        QVERIFY(isEncryptedIndexFile(file));
        QString err;
        auto good = deriveMasterKey("secret", kf, file, &err);
        QVERIFY(good && verifyMasterKey(file, *good));
        auto noKeyFile = deriveMasterKey("secret", {}, file, &err);
        QVERIFY(noKeyFile && !verifyMasterKey(file, *noKeyFile));
        auto wrongPw = deriveMasterKey("Secret", kf, file, &err);
        QVERIFY(wrongPw && !verifyMasterKey(file, *wrongPw));
        auto otherKf = deriveMasterKey("secret", randomKeyFileData(), file, &err);
        QVERIFY(otherKf && !verifyMasterKey(file, *otherKf));
    }

    void encryptedIndexFile()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/data");
        makeFile(root + QStringLiteral("/very_private_tax_return_2025.pdf"), 10);
        IndexConfig c;
        c.roots = {root};
        c.useNtfsMft = false;
        std::atomic<bool> cancel{false};
        Scanner s(c, &cancel);
        auto ix = s.scanAll();
        const QString file = tmp.path() + QStringLiteral("/index.usdb");
        auto key = deriveNewMasterKey("pw", {}, kFast);
        QString err;
        QVERIFY2(saveIndex(*ix, file, c.fingerprint(), &err, key.get()), qPrintable(err));
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray raw = f.readAll();
        f.close();
        QVERIFY(!raw.contains("very_private_tax_return"));
        QVERIFY(!raw.contains("data"));
        QVERIFY(!loadIndex(file, c.fingerprint(), &err)); // no key: locked
        QVERIFY(err.contains(QStringLiteral("locked")));
        auto back = loadIndex(file, c.fingerprint(), &err, key.get());
        QVERIFY2(back, qPrintable(err));
        QCOMPARE(listing(*back), listing(*ix));
        auto wrong = deriveMasterKey("nope", {}, file, &err);
        QVERIFY(!loadIndex(file, c.fingerprint(), &err, wrong.get()));
    }

    void managerEncryptedAndLock()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/m");
        makeFile(root + QStringLiteral("/locked_away.txt"), 1);
        const QString db = tmp.path() + QStringLiteral("/idx.usdb");
        IndexConfig c;
        c.roots = {root};
        c.useNtfsMft = false;
        c.watch = false;
        auto key = deriveNewMasterKey("pw", {}, kFast);
        {
            IndexManager m;
            m.setDatabasePath(db);
            m.setPersistence(IndexManager::Persistence::Encrypted);
            m.setMasterKey(key);
            m.start(c, false);
            QVERIFY(m.waitIdle(30000));
            QCOMPARE(find(m.snapshot(), QStringLiteral("locked_away")).ids.size(), size_t(1));
            m.lock();
            QVERIFY(!m.snapshot());
            QCOMPARE(m.state(), IndexManager::State::Locked);
            QVERIFY(!m.masterKey());
        }
        QVERIFY(isEncryptedIndexFile(db));
        // Unlock: the saved index is searchable before any rescan finishes.
        IndexManager m2;
        m2.setDatabasePath(db);
        m2.setPersistence(IndexManager::Persistence::Encrypted);
        m2.setMasterKey(key);
        IndexConfig slow = c;
        slow.testDelayMsPerFolder = 1500;
        m2.start(slow, true);
        QTRY_VERIFY_WITH_TIMEOUT(m2.snapshot() != nullptr, 2000);
        QCOMPARE(find(m2.snapshot(), QStringLiteral("locked_away")).ids.size(), size_t(1));
        QVERIFY(m2.waitIdle(30000));
    }

    void forgetOnRestart()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/f");
        makeFile(root + QStringLiteral("/a.txt"), 1);
        const QString db = tmp.path() + QStringLiteral("/idx.usdb");
        makeFile(db, 5000); // a leftover from an earlier session
        IndexConfig c;
        c.roots = {root};
        c.useNtfsMft = false;
        c.watch = false;
        {
            IndexManager m;
            m.setDatabasePath(db);
            m.setPersistence(IndexManager::Persistence::None);
            QVERIFY(!QFile::exists(db)); // shredded straight away
            m.start(c, true);
            QVERIFY(m.waitIdle(30000));
            QCOMPARE(find(m.snapshot(), QStringLiteral("a.txt")).ids.size(), size_t(1));
            m.saveNow();
        }
        QVERIFY(!QFile::exists(db)); // nothing written, even on exit
    }
};

QTEST_GUILESS_MAIN(TestCrypto)
#include "tst_crypto.moc"
