// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Main window smoke test (runs with QT_QPA_PLATFORM=offscreen in CI).
#include "testutil.h"

#include "core/indexmanager.h"
#include "gui/mainwindow.h"
#include "gui/resultmodel.h"
#include "gui/securitydialogs.h"
#include "gui/settingsdialog.h"
#include "gui/theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFont>
#include <QLabel>
#include <QTabWidget>
#include <QPushButton>
#include <QLineEdit>
#include <QStandardPaths>
#include <QTemporaryDir>

using namespace us;
using namespace testutil;

class TestGui : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QApplication::setOrganizationName(QStringLiteral("USearchTest"));
        QApplication::setApplicationName(QStringLiteral("USearchTest"));
    }

    void typeSortAndUpdate()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/gui");
        makeFile(root + QStringLiteral("/alpha_small.txt"), 10);
        makeFile(root + QStringLiteral("/alpha_big.txt"), 100000);
        makeFile(root + QStringLiteral("/beta.txt"), 5);
        IndexConfig c;
        c.roots = {root};
        c.useNtfsMft = false;
        c.watch = true;
        IndexManager m;
        m.setDatabasePath(QString());
        m.setUpdateDelay(200);
        m.start(c, false);
        QVERIFY(m.waitIdle(30000));

        MainWindow w(&m);
        w.show();
        ResultModel *model = w.model();
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, 5000);

        QTest::keyClicks(w.searchEdit(), QStringLiteral("alpha"));
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 2, 5000);
        QCOMPARE(model->name(0), QStringLiteral("alpha_big.txt"));

        model->sort(ResultModel::SizeCol, Qt::AscendingOrder);
        QTRY_COMPARE_WITH_TIMEOUT(model->name(0), QStringLiteral("alpha_small.txt"), 5000);
        QCOMPARE(model->data(model->index(0, ResultModel::SizeCol), Qt::DisplayRole).toString(), QStringLiteral("10 B"));
        QCOMPARE(QDir::toNativeSeparators(model->folderPath(0)), nat(root));

        // A new matching file appears in the open window by itself.
        QTest::qWait(500);
        makeFile(root + QStringLiteral("/alpha_new.txt"), 50);
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, 15000);

        w.searchEdit()->clear();
        QTest::keyClicks(w.searchEdit(), QStringLiteral("nothing_matches_this"));
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 0, 5000);
        w.close();
    }

    // Pins go to the top (bold); a dupe: search groups copies and the content
    // check keeps only identical files, and stays on screen through live updates.
    void pinsAndDuplicates()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/pd");
        makeFile(root + QStringLiteral("/a/zz_last.txt"), 10);
        makeFile(root + QStringLiteral("/a/copy.bin"), 300);
        makeFile(root + QStringLiteral("/b/copy.bin"), 300);
        makeFile(root + QStringLiteral("/c/aa_first.txt"), 10);
        {
            QFile f(root + QStringLiteral("/c/copy.bin")); // same name and size, other bytes
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(300, 'k'));
        }
        IndexConfig c;
        c.roots = {root};
        c.useNtfsMft = false;
        c.watch = true;
        IndexManager m;
        m.setUpdateDelay(200);
        m.start(c, false);
        QVERIFY(m.waitIdle(30000));
        MainWindow w(&m);
        w.show();
        ResultModel *model = w.model();
        w.setPinsForTest({});
        QTest::keyClicks(w.searchEdit(), QStringLiteral("file: .txt"));
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 2, 5000);
        QCOMPARE(model->name(0), QStringLiteral("aa_first.txt"));
        w.setPinsForTest({model->fullPath(1)}); // pin zz_last.txt
        QTRY_COMPARE_WITH_TIMEOUT(model->name(0), QStringLiteral("zz_last.txt"), 5000);
        QVERIFY(model->data(model->index(0, 0), Qt::FontRole).value<QFont>().bold());
        QVERIFY(!model->data(model->index(1, 0), Qt::FontRole).isValid());
        QCOMPARE(loadPins(), w.pins()); // saved

        w.searchEdit()->setText(QStringLiteral("dupe:"));
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, 5000); // three copy.bin, same name and size
        QCOMPARE(model->result()->groups, size_t(1));
        QVERIFY(w.runContentCheck(false));
        QCOMPARE(model->rowCount(), 2); // c/copy.bin has other bytes
        const QString other = nat(root + QStringLiteral("/c/copy.bin"));
        QVERIFY(model->fullPath(0) != other && model->fullPath(1) != other);
        // A live update does not replace the content check view.
        makeFile(root + QStringLiteral("/d/new.txt"), 1);
        QTest::qWait(1500);
        QCOMPARE(model->rowCount(), 2);
        w.setPinsForTest({});
        w.close();
    }

    // Settings > Privacy & security: the strength dropdown sits next to
    // "Change master password…", follows the encrypt checkbox and is returned by privacy().
    void strengthControl()
    {
        IndexConfig c;
        c.roots = {QDir::tempPath()};
        PrivacyConfig p;
        p.encrypt = true;
        p.kdfStrength = int(KdfStrength::Strong);
        p.cipher = int(Cipher::Aes256);
        SettingsDialog d(c, p, QString(), nullptr, 4096, QStringLiteral("index 383 MB, in memory"));
        // Four tabs, so the dialog fits small screens.
        QCOMPARE(d.tabs()->count(), 4);
        QCOMPARE(d.tabs()->tabText(2), QStringLiteral("Privacy"));
        // Memory limit: 256 MB default, 1-16 GB choices.
        auto *mem = d.findChild<QComboBox *>(QStringLiteral("memoryLimit"));
        QVERIFY(mem);
        QCOMPARE(mem->count(), 6);
        QCOMPARE(mem->itemData(0).toInt(), 256);
        QCOMPARE(mem->itemData(5).toInt(), 16384);
        QCOMPARE(d.memoryLimitMiB(), 4096);
        mem->setCurrentIndex(0);
        QCOMPARE(d.memoryLimitMiB(), 256);
        QVERIFY(d.findChild<QLabel *>(QStringLiteral("memoryNow")));
        // Cipher choice.
        auto *cipher = d.findChild<QComboBox *>(QStringLiteral("cipher"));
        QVERIFY(cipher);
        QCOMPARE(cipher->count(), 2);
        QCOMPARE(d.privacy().cipher, int(Cipher::Aes256));
        cipher->setCurrentIndex(cipher->findData(int(Cipher::XChaCha20)));
        QCOMPARE(d.privacy().cipher, int(Cipher::XChaCha20));
        QComboBox *box = d.findChild<QComboBox *>(QStringLiteral("kdfStrength"));
        QVERIFY(box);
        QCOMPARE(box->count(), 3);
        QCOMPARE(box->currentText(), kdfStrengthLabel(KdfStrength::Strong));
        QVERIFY(box->isEnabled());
        QPushButton *change = nullptr;
        for (QPushButton *b : d.findChildren<QPushButton *>())
            if (b->text().startsWith(QStringLiteral("Change master password")))
                change = b;
        QVERIFY(change);
        QCOMPARE(box->parentWidget(), change->parentWidget()); // same row in the privacy group
        box->setCurrentIndex(box->findData(int(KdfStrength::Fast)));
        QCOMPARE(d.privacy().kdfStrength, int(KdfStrength::Fast));
        QCheckBox *encrypt = nullptr;
        for (QCheckBox *cb : d.findChildren<QCheckBox *>())
            if (cb->text().startsWith(QStringLiteral("Encrypt")))
                encrypt = cb;
        QVERIFY(encrypt);
        encrypt->setChecked(false);
        QVERIFY(!box->isEnabled());
        encrypt->setChecked(true);
        QVERIFY(box->isEnabled());
        QVERIFY(kdfStrengthHint(KdfStrength::Strong).contains(QStringLiteral("512 MiB")));
    }

    void themes()
    {
        applyTheme(Theme::Dark);
        QVERIFY(QApplication::palette().color(QPalette::Window).lightness() < 80);
        QVERIFY(QApplication::palette().color(QPalette::Text).lightness() > 180);
        QCOMPARE(currentTheme(), Theme::Dark);
        applyTheme(Theme::Light);
        QVERIFY(QApplication::palette().color(QPalette::Window).lightness() > 150);
        applyTheme(Theme::System);
        QCOMPARE(currentTheme(), Theme::System);
        QCOMPARE(themeFromString(themeToString(Theme::Light)), Theme::Light);
        QCOMPARE(themeFromString(QStringLiteral("garbage")), Theme::Dark);
    }
};

QTEST_MAIN(TestGui)
#include "tst_gui.moc"
