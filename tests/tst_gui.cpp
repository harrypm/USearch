// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Main window smoke test (runs with QT_QPA_PLATFORM=offscreen in CI).
#include "testutil.h"
#include "releasenotes_sample.h"

#include "core/fileops.h"
#include "core/filetype.h"
#include "core/indexmanager.h"
#include "core/updater.h"
#include "gui/mainwindow.h"
#include "gui/openwith.h"
#include "gui/resultmodel.h"
#include "gui/securitydialogs.h"
#include "gui/settingsdialog.h"
#include "gui/theme.h"
#include "gui/updatedialog.h"

#include <QAction>
#include <QApplication>
#include <QHeaderView>
#include <QScrollBar>
#include <QSettings>
#include <QStatusBar>
#include <QTextBrowser>
#include <QTextDocument>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QUrl>
#include <QCheckBox>
#include <QComboBox>
#include <QFont>
#include <QLabel>
#include <QTabWidget>
#include <QTableView>
#include <QItemSelectionModel>
#include <QPushButton>
#include <QLineEdit>
#include <QStandardPaths>
#include <QTemporaryDir>

using namespace us;
using namespace testutil;

class TestGui : public QObject {
    Q_OBJECT
    static void clearWindowSettings()
    {
        QSettings s;
        for (const char *key : {"window/geometry", "window/header", "window/header2", "view", "search/filter"})
            s.remove(QLatin1String(key));
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QApplication::setOrganizationName(QStringLiteral("USearchTest"));
        QApplication::setApplicationName(QStringLiteral("USearchTest"));
    }

    // Each test starts like a first run of the window (QSettings outlive the tests:
    // on Windows they are in the registry).
    void init() { clearWindowSettings(); }
    void cleanup() { clearWindowSettings(); }

    // The update window: notes with "<user>" in them come out whole, alerts and the
    // Downloads table are cleaned up, Install now is the default, Esc is Later.
    // USEARCH_GRAB_DIR=<folder> saves a picture of it (update-dialog.png) to look at.
    void updateDialog()
    {
        ReleaseInfo info;
        info.version = QStringLiteral("1.0.2");
        info.notes = QString::fromUtf8(kSampleReleaseNotes);
        info.assetName = QStringLiteral("usearch_1.0.2_windows_x86_64_setup.exe");
        info.assetSize = 25 * 1024 * 1024;
        info.page = QUrl(QStringLiteral("https://example.invalid/releases/v1.0.2"));
        info.published = QDateTime::fromString(QStringLiteral("2026-12-24T12:00:00Z"), Qt::ISODate);
        UpdateDialog d(info, QStringLiteral("USearch"), QStringLiteral("1.0.1"), QStringLiteral("Windows, installed"), true);
        d.show();
        QVERIFY(QTest::qWaitForWindowExposed(&d));
        const QString text = d.notesView()->toPlainText();
        QVERIFY2(text.contains(QStringLiteral("/media/<user>, /run/media/<user> and /mnt")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("Same index file as 1.0.1")), qPrintable(text)); // after "<user>"
        QVERIFY(text.contains(QStringLiteral("Install now downloads usearch_1.0.2_windows_x86_64_setup.exe")));
        QVERIFY(!text.contains(QStringLiteral("[!WARNING]"))); // ("[!NOTE]" stays in the sample's code block)
        QVERIFY(!text.contains(QStringLiteral("Not sure which one")));
        QVERIFY(!text.contains(QStringLiteral("Platform")));
        QVERIFY(text.contains(QStringLiteral("Warning:")));
        {
            // Notes longer than the window open at the top, not at the end.
            ReleaseInfo longer = info;
            longer.notes = QString::fromUtf8(kSampleReleaseNotes).repeated(4);
            UpdateDialog ld(longer, QStringLiteral("USearch"), QStringLiteral("1.0.1"), QStringLiteral("x"), true);
            ld.show();
            QVERIFY(QTest::qWaitForWindowExposed(&ld));
            QVERIFY(ld.notesView()->verticalScrollBar()->maximum() > 0);
            QCOMPARE(ld.notesView()->verticalScrollBar()->value(), 0);
        }
        // For the record: the same notes read with HTML allowed (Qt's default).
        QTextDocument withHtml;
        withHtml.setMarkdown(prepareReleaseNotes(info, true));
        qInfo() << "with HTML allowed, the text after <user> is"
                << (withHtml.toPlainText().contains(QStringLiteral("Same index file")) ? "shown" : "lost");

        QPushButton *install = nullptr, *skip = nullptr;
        for (QPushButton *b : d.findChildren<QPushButton *>()) {
            if (b->text() == QLatin1String("Install now"))
                install = b;
            else if (b->text() == QLatin1String("Skip this version"))
                skip = b;
        }
        QVERIFY(install && skip);
        QVERIFY(install->isDefault());
        if (qEnvironmentVariableIsSet("USEARCH_GRAB_DIR")) {
            const QString png = qEnvironmentVariable("USEARCH_GRAB_DIR") + QStringLiteral("/update-dialog.png");
            QVERIFY(d.grab().save(png));
            qInfo() << "saved" << png << d.size();
            // USEARCH_NOTES_FILE=<release body .md>: the same window with real notes.
            QFile real(qEnvironmentVariable("USEARCH_NOTES_FILE"));
            if (real.open(QIODevice::ReadOnly)) {
                ReleaseInfo r = info;
                r.notes = QString::fromUtf8(real.readAll());
                UpdateDialog rd(r, QStringLiteral("USearch"), QStringLiteral("1.0.1"), QStringLiteral("Windows, installed"), true);
                rd.show();
                QVERIFY(QTest::qWaitForWindowExposed(&rd));
                QVERIFY(rd.grab().save(qEnvironmentVariable("USEARCH_GRAB_DIR") + QStringLiteral("/update-dialog-real.png")));
                QFile txt(qEnvironmentVariable("USEARCH_GRAB_DIR") + QStringLiteral("/update-dialog-real.txt"));
                QVERIFY(txt.open(QIODevice::WriteOnly));
                txt.write(rd.notesView()->toPlainText().toUtf8());
            }
        }
        QTest::keyClick(&d, Qt::Key_Escape);
        QCOMPARE(d.choice(), UpdateDialog::Later);
        QCOMPARE(d.result(), int(QDialog::Rejected));
        d.show();
        skip->click();
        QCOMPARE(d.choice(), UpdateDialog::Skip);

        // A copy that only checks: no Install now, the release page is the default.
        UpdateDialog dev(info, QStringLiteral("USearch"), QStringLiteral("1.0.1"), QString(), false);
        bool hasInstall = false;
        for (QPushButton *b : dev.findChildren<QPushButton *>()) {
            hasInstall |= b->text() == QLatin1String("Install now");
            if (b->text() == QLatin1String("Open release page"))
                QVERIFY(b->isDefault());
        }
        QVERIFY(!hasInstall);
        QVERIFY(dev.notesView()->toPlainText().contains(QStringLiteral("cannot install updates itself")));
    }

    // View menu as in FSearch: filter drop-down, search button, status bar, columns; the
    // list fills the window on first open; all of it comes back the next time.
    void viewMenu()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/view");
        makeFile(root + QStringLiteral("/song.mp3"), 10);
        makeFile(root + QStringLiteral("/picture.png"), 20);
        makeFile(root + QStringLiteral("/sub/report.pdf"), 30);
        IndexConfig c;
        c.roots = {root};
        c.useNtfsMft = false;
        c.watch = false;
        IndexManager m;
        m.setDatabasePath(QString());
        m.start(c, false);
        QVERIFY(m.waitIdle(30000));

        auto rowOf = [](ResultModel *model, const QString &name) {
            for (int r = 0; r < model->rowCount(); ++r) {
                if (model->name(r) == name)
                    return r;
            }
            return -1;
        };
        {
            MainWindow w(&m);
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            ResultModel *model = w.model();
            QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 4, 5000);
            QVERIFY(w.filterBox()->isVisible());
            QVERIFY(!w.searchButton()->isVisible());
            QVERIFY(w.statusBar()->isVisible());

            // First open: Path takes the width that is left, so nothing is empty on the right.
            QHeaderView *h = w.resultView()->horizontalHeader();
            QVERIFY(h->isSectionHidden(ResultModel::TypeCol));
            QVERIFY(!h->isSectionHidden(ResultModel::ExtCol));
            QCOMPARE(h->sectionResizeMode(ResultModel::PathCol), QHeaderView::Stretch);
            auto shownWidth = [h] {
                int total = 0;
                for (int col = 0; col < ResultModel::ColumnCount; ++col)
                    total += h->isSectionHidden(col) ? 0 : h->sectionSize(col);
                return total;
            };
            QTRY_COMPARE_WITH_TIMEOUT(shownWidth(), w.resultView()->viewport()->width(), 2000);
            if (qEnvironmentVariableIsSet("USEARCH_GRAB_DIR"))
                QVERIFY(w.grab().save(qEnvironmentVariable("USEARCH_GRAB_DIR") + QStringLiteral("/first-open.png")));

            // Filter drop-down.
            w.setResultFilter(QStringLiteral("audio"));
            QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 1, 5000);
            QCOMPARE(model->name(0), QStringLiteral("song.mp3"));
            w.setResultFilter(QStringLiteral("folders"));
            QTRY_COMPARE_WITH_TIMEOUT(model->name(0), QStringLiteral("sub"), 5000);
            QCOMPARE(model->rowCount(), 1);
            QTest::keyClicks(w.searchEdit(), QStringLiteral("song"));
            QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 0, 5000); // the filter and the query both apply
            w.searchEdit()->clear();
            // Hiding the filter shows everything again.
            w.filterAction()->setChecked(false);
            QVERIFY(!w.filterBox()->isVisible());
            QCOMPARE(w.resultFilter(), QStringLiteral("all"));
            QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 4, 5000);
            w.filterAction()->setChecked(true);

            // Type and Extension columns.
            w.columnAction(ResultModel::TypeCol)->setChecked(true);
            QVERIFY(!h->isSectionHidden(ResultModel::TypeCol));
            const int song = rowOf(model, QStringLiteral("song.mp3"));
            QVERIFY(song >= 0);
            QCOMPARE(model->data(model->index(song, ResultModel::ExtCol), Qt::DisplayRole).toString(), QStringLiteral("mp3"));
            QCOMPARE(model->data(model->index(song, ResultModel::TypeCol), Qt::DisplayRole).toString(),
                     fileTypeName("mp3", false));
            QCOMPARE(model->data(model->index(rowOf(model, QStringLiteral("sub")), ResultModel::TypeCol), Qt::DisplayRole)
                         .toString(),
                     fileTypeName("", true));
            h->setSortIndicator(ResultModel::TypeCol, Qt::AscendingOrder); // as a header click
            QTRY_COMPARE_WITH_TIMEOUT(model->name(0), QStringLiteral("sub"), 5000); // folders first
            QCOMPARE(model->sortKey(), SortKey::Kind);
            h->setSortIndicator(ResultModel::ExtCol, Qt::AscendingOrder);
            QCOMPARE(model->sortKey(), SortKey::Type);

            // Without Path, Name takes the spare width; with Path back, Path does again.
            w.columnAction(ResultModel::PathCol)->setChecked(false);
            QCOMPARE(h->sectionResizeMode(ResultModel::NameCol), QHeaderView::Stretch);
            QTRY_COMPARE_WITH_TIMEOUT(shownWidth(), w.resultView()->viewport()->width(), 2000);
            w.columnAction(ResultModel::PathCol)->setChecked(true);
            QCOMPARE(h->sectionResizeMode(ResultModel::PathCol), QHeaderView::Stretch);
            QCOMPARE(h->sectionResizeMode(ResultModel::NameCol), QHeaderView::Interactive);
            QCOMPARE(h->sectionSize(ResultModel::NameCol), 300);
            w.columnAction(ResultModel::ExtCol)->setChecked(false);

            // Search button and status bar.
            w.searchButtonAction()->setChecked(true);
            QVERIFY(w.searchButton()->isVisible());
            w.statusBarAction()->setChecked(false);
            QVERIFY(!w.statusBar()->isVisible());
            w.setResultFilter(QStringLiteral("pictures"));
            QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 1, 5000);
            w.close();
        }
        // The next window comes back the same.
        MainWindow w(&m);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(!w.statusBar()->isVisible());
        QVERIFY(!w.statusBarAction()->isChecked());
        QVERIFY(w.searchButton()->isVisible());
        QCOMPARE(w.resultFilter(), QStringLiteral("pictures"));
        QTRY_COMPARE_WITH_TIMEOUT(w.model()->rowCount(), 1, 5000);
        QCOMPARE(w.model()->name(0), QStringLiteral("picture.png"));
        QHeaderView *h = w.resultView()->horizontalHeader();
        QVERIFY(!h->isSectionHidden(ResultModel::TypeCol));
        QVERIFY(h->isSectionHidden(ResultModel::ExtCol));
        QVERIFY(w.columnAction(ResultModel::TypeCol)->isChecked());
        QVERIFY(!w.columnAction(ResultModel::ExtCol)->isChecked());
        QCOMPARE(h->sectionResizeMode(ResultModel::PathCol), QHeaderView::Stretch);
        QCOMPARE(w.model()->sortKey(), SortKey::Type); // the Extension sort from before
        w.close();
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

    // Selected results stay selected (the same files, not the same row numbers) when a
    // live update moves rows, and when the sort order changes.
    void selectionSurvivesUpdates()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/sel");
        for (int i = 10; i < 30; ++i)
            makeFile(root + QStringLiteral("/item_%1.txt").arg(i), i);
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
        auto *view = w.findChild<QTableView *>();
        QVERIFY(view);
        QTest::keyClicks(w.searchEdit(), QStringLiteral("item_"));
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 20, 5000);

        auto rowOf = [&](const QString &name) {
            for (int r = 0; r < model->rowCount(); ++r) {
                if (model->name(r) == name)
                    return r;
            }
            return -1;
        };
        auto selectedNames = [&] {
            QStringList out;
            for (const QModelIndex &i : view->selectionModel()->selectedRows())
                out << model->name(i.row());
            out.sort();
            return out;
        };
        // A group of three, not next to each other (Ctrl+click style).
        const QStringList group = {QStringLiteral("item_12.txt"), QStringLiteral("item_15.txt"), QStringLiteral("item_27.txt")};
        for (const QString &n : group) {
            view->selectionModel()->select(model->index(rowOf(n), 0),
                                           QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
        view->selectionModel()->setCurrentIndex(model->index(rowOf(QStringLiteral("item_15.txt")), 0),
                                                QItemSelectionModel::NoUpdate);
        QCOMPARE(selectedNames(), group);

        // New files sort in front of them: every row moves down.
        QTest::qWait(500);
        const quint64 before = w.lastFinishedId();
        makeFile(root + QStringLiteral("/item_00a.txt"), 1);
        makeFile(root + QStringLiteral("/item_00b.txt"), 1);
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 22, 15000);
        QVERIFY(w.lastFinishedId() > before);
        QCOMPARE(selectedNames(), group);
        QCOMPARE(model->name(view->currentIndex().row()), QStringLiteral("item_15.txt"));

        // A selected file deleted on disk drops out of the selection, the others stay.
        QVERIFY(QFile::remove(root + QStringLiteral("/item_27.txt")));
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 21, 15000);
        QCOMPARE(selectedNames(), (QStringList{QStringLiteral("item_12.txt"), QStringLiteral("item_15.txt")}));

        // Another sort order: same files selected.
        model->sort(ResultModel::SizeCol, Qt::DescendingOrder);
        QTRY_COMPARE_WITH_TIMEOUT(model->sortKey(), SortKey::Size, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(model->name(0), QStringLiteral("item_29.txt"), 5000);
        QCOMPARE(selectedNames(), (QStringList{QStringLiteral("item_12.txt"), QStringLiteral("item_15.txt")}));

        // A new search starts afresh.
        w.searchEdit()->clear();
        QTest::keyClicks(w.searchEdit(), QStringLiteral("item_2"));
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 9, 5000);
        QVERIFY(view->selectionModel()->selectedRows().isEmpty());
        w.close();
    }

    // Delete / Shift+Delete: always asked first; to the Bin or for good; never drive
    // roots, indexed locations or mount points.
    void deleteAsksFirst()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/del");
        makeFile(root + QStringLiteral("/keep_me.txt"), 1);
        makeFile(root + QStringLiteral("/gone_for_good.txt"), 1);
        makeFile(root + QStringLiteral("/old_folder/inside_old.txt"), 1);
        makeFile(root + QStringLiteral("/to_the_bin_usearch_test.txt"), 1);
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
        auto *view = w.findChild<QTableView *>();
        QVERIFY(view);
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 5, 5000);

        auto select = [&](const QStringList &names) {
            view->selectionModel()->clearSelection();
            for (int r = 0; r < model->rowCount(); ++r) {
                if (names.contains(model->name(r)))
                    view->selectionModel()->select(model->index(r, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
            }
        };
        QStringList asked;
        bool answer = false;
        w.setConfirmDeleteForTest([&](const QString &q) {
            asked << q;
            return answer;
        });

        // Cancelled: nothing happens.
        select({QStringLiteral("gone_for_good.txt")});
        w.deleteSelected(true);
        QCOMPARE(asked.size(), 1);
        QVERIFY(asked.last().contains(QStringLiteral("permanently")));
        QVERIFY(asked.last().contains(QStringLiteral("cannot be undone")));
        QVERIFY(QFile::exists(root + QStringLiteral("/gone_for_good.txt")));

        // Yes: deleted, and gone from the results without waiting for a rescan. A folder
        // and a file inside it are one deletion (asked about once, as one item).
        answer = true;
        select({QStringLiteral("gone_for_good.txt"), QStringLiteral("old_folder"), QStringLiteral("inside_old.txt")});
        w.deleteSelected(true);
        QCOMPARE(asked.size(), 2);
        QVERIFY(asked.last().contains(QStringLiteral("2 items")));
        QVERIFY(!asked.last().contains(QStringLiteral("inside_old.txt")));
        QVERIFY(!QFile::exists(root + QStringLiteral("/gone_for_good.txt")));
        QVERIFY(!QFileInfo::exists(root + QStringLiteral("/old_folder")));
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 2, 15000);

        // To the Bin (Qt's test-mode Bin on Linux: ~/.qttest/share/Trash).
        select({QStringLiteral("to_the_bin_usearch_test.txt")});
        w.deleteSelected(false);
        QCOMPARE(asked.size(), 3);
        QVERIFY(asked.last().contains(QStringLiteral("Bin")));
        QVERIFY(!QFile::exists(root + QStringLiteral("/to_the_bin_usearch_test.txt")));
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 1, 15000);
#if defined(__linux__)
        const QString trash = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Trash");
        QDir(trash + QStringLiteral("/files")).remove(QStringLiteral("to_the_bin_usearch_test.txt"));
        QDir(trash + QStringLiteral("/info")).remove(QStringLiteral("to_the_bin_usearch_test.txt.trashinfo"));
#endif
        QVERIFY(QFile::exists(root + QStringLiteral("/keep_me.txt")));

        // Never: a drive root, an indexed location, a mount point (asked nothing).
        QVERIFY(!deleteRefusal(QDir::rootPath(), {}).isEmpty());
        QVERIFY(!deleteRefusal(root, {root}).isEmpty());
        QVERIFY(deleteRefusal(root + QStringLiteral("/keep_me.txt"), {root}).isEmpty());
#if defined(__linux__)
        if (QFileInfo(QStringLiteral("/proc")).isDir())
            QVERIFY(!deleteRefusal(QStringLiteral("/proc"), {}).isEmpty()); // a mount point
#endif
        QCOMPARE(asked.size(), 3);
        w.close();
    }
    // F2 / Rename…: asks for the name, says what is wrong, never replaces anything, keeps
    // pins and the selection, never renames roots or indexed locations.
    void renameAsksAndKeepsPins()
    {
        QTemporaryDir tmp;
        const QString root = tmp.path() + QStringLiteral("/ren");
        makeFile(root + QStringLiteral("/notes.txt"), 1);
        makeFile(root + QStringLiteral("/taken.txt"), 1);
        makeFile(root + QStringLiteral("/old_folder/pinned_inside.txt"), 1);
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
        auto *view = w.findChild<QTableView *>();
        QVERIFY(view);
        QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 4, 5000);
        auto rowOf = [&](const QString &name) {
            for (int r = 0; r < model->rowCount(); ++r) {
                if (model->name(r) == name)
                    return r;
            }
            return -1;
        };
        auto choose = [&](const QString &name) {
            const int r = rowOf(name);
            QVERIFY(r >= 0);
            view->selectionModel()->setCurrentIndex(model->index(r, 0),
                                                    QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        };
        const QString pinned = QDir(root).absoluteFilePath(QStringLiteral("old_folder/pinned_inside.txt"));
        w.setPinsForTest({pinned});

        // Answers in turn; each problem is reported back before the next answer.
        QStringList answers, problems, offered;
        w.setRenameForTest([&](const QString &current, const QString &problem) {
            offered << current;
            problems << problem;
            return answers.isEmpty() ? QString() : answers.takeFirst();
        });

        // A bad name, then a name that is taken, then a good one.
        choose(QStringLiteral("notes.txt"));
        answers = {QStringLiteral("a/b.txt"), QStringLiteral("taken.txt"), QStringLiteral("renamed notes.txt")};
        w.renameSelected();
        QCOMPARE(offered.first(), QStringLiteral("notes.txt"));
        QCOMPARE(problems.size(), 3);
        QVERIFY(problems.at(0).isEmpty());
        QVERIFY2(problems.at(1).contains(QStringLiteral("/")), qPrintable(problems.at(1)));
        QVERIFY2(problems.at(2).contains(QStringLiteral("already exists")), qPrintable(problems.at(2)));
        QVERIFY(QFile::exists(root + QStringLiteral("/renamed notes.txt")));
        QVERIFY(!QFile::exists(root + QStringLiteral("/notes.txt")));
        QVERIFY(QFile::exists(root + QStringLiteral("/taken.txt")));
        // Shown without waiting for a rescan, and selected.
        QTRY_VERIFY_WITH_TIMEOUT(rowOf(QStringLiteral("renamed notes.txt")) >= 0, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(view->currentIndex().row(), rowOf(QStringLiteral("renamed notes.txt")), 5000);
        QCOMPARE(rowOf(QStringLiteral("notes.txt")), -1);

        // Only the case changes (on Windows and macOS drives too).
        problems.clear();
        offered.clear();
        choose(QStringLiteral("taken.txt"));
        answers = {QStringLiteral("Taken.txt")};
        w.renameSelected();
        QCOMPARE(problems.size(), 1);
        QVERIFY(QDir(root).entryList(QDir::Files).contains(QStringLiteral("Taken.txt")));
        QTRY_VERIFY_WITH_TIMEOUT(rowOf(QStringLiteral("Taken.txt")) >= 0, 15000);

        // A folder: the pin inside it follows.
        choose(QStringLiteral("old_folder"));
        answers = {QStringLiteral("new_folder")};
        w.renameSelected();
        QVERIFY(QFile::exists(root + QStringLiteral("/new_folder/pinned_inside.txt")));
        QCOMPARE(w.pins(), QStringList{QDir(root).absoluteFilePath(QStringLiteral("new_folder/pinned_inside.txt"))});
        QTRY_VERIFY_WITH_TIMEOUT(rowOf(QStringLiteral("new_folder")) >= 0, 15000);

        // Cancelled: nothing changes.
        choose(QStringLiteral("Taken.txt"));
        answers = {};
        w.renameSelected();
        QVERIFY(QFile::exists(root + QStringLiteral("/Taken.txt")));

        // Never: drive roots and indexed locations (refused before asking).
        QVERIFY(!renameRefusal(QDir::rootPath(), {}).isEmpty());
        QVERIFY(!renameRefusal(root, {root}).isEmpty());
        QVERIFY(renameRefusal(root + QStringLiteral("/Taken.txt"), {root}).isEmpty());
        QVERIFY(!invalidNameReason(QString()).isEmpty());
        QVERIFY(!invalidNameReason(QStringLiteral("..")).isEmpty());
        QVERIFY(invalidNameReason(QStringLiteral("fine name (1).txt")).isEmpty());
#ifdef _WIN32
        QVERIFY(!invalidNameReason(QStringLiteral("what?.txt")).isEmpty());
        QVERIFY(!invalidNameReason(QStringLiteral("CON.txt")).isEmpty());
        QVERIFY(!invalidNameReason(QStringLiteral("trailing.")).isEmpty());
#endif
        w.setPinsForTest({});
        w.close();
    }

    // Open with on Linux: .desktop files, mimeapps.list defaults / added / removed, Exec
    // field codes. Plain Qt, so it is checked on every system.
    void openWithDesktopFiles()
    {
        QTemporaryDir tmp;
        const QString apps = tmp.path() + QStringLiteral("/data/applications");
        const QString config = tmp.path() + QStringLiteral("/config");
        QVERIFY(QDir().mkpath(apps + QStringLiteral("/vendor")));
        QVERIFY(QDir().mkpath(config));
        // Exec must name a program that exists: this test binary does.
        const QString exe = QCoreApplication::applicationFilePath();
        auto write = [](const QString &file, const QString &text) {
            QFile f(file);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
            f.write(text.toUtf8());
        };
        write(apps + QStringLiteral("/editor.desktop"),
              QStringLiteral("[Desktop Entry]\nType=Application\nName=Editor\nName[xx]=Other\nExec=\"%1\" --new %F\n"
                             "Icon=accessories-text-editor\nMimeType=text/plain;\n").arg(exe));
        write(apps + QStringLiteral("/viewer.desktop"),
              QStringLiteral("[Desktop Entry]\nType=Application\nName=Viewer\nExec=\"%1\" \"--title=%c\" %u\n"
                             "MimeType=text/plain;image/png;\n").arg(exe));
        write(apps + QStringLiteral("/hidden.desktop"),
              QStringLiteral("[Desktop Entry]\nType=Application\nName=Hidden\nHidden=true\nExec=\"%1\" %f\nMimeType=text/plain;\n").arg(exe));
        write(apps + QStringLiteral("/gone.desktop"),
              QStringLiteral("[Desktop Entry]\nType=Application\nName=Gone\nExec=/no/such/program %f\nMimeType=text/plain;\n"));
        write(apps + QStringLiteral("/removed.desktop"),
              QStringLiteral("[Desktop Entry]\nType=Application\nName=Removed\nExec=\"%1\" %f\nMimeType=text/plain;\n").arg(exe));
        write(apps + QStringLiteral("/vendor/added.desktop"),
              QStringLiteral("[Desktop Entry]\nType=Application\nName=Added\nExec=\"%1\"\n").arg(exe));
        write(config + QStringLiteral("/mimeapps.list"),
              QStringLiteral("[Default Applications]\ntext/plain=missing.desktop;viewer.desktop;\n"
                             "[Added Associations]\ntext/plain=vendor-added.desktop;\n"
                             "[Removed Associations]\ntext/plain=removed.desktop;\n"));

        const QList<DesktopApp> all = allDesktopApps({apps});
        QStringList allIds;
        for (const DesktopApp &a : all)
            allIds << a.id;
        allIds.sort();
        QCOMPARE(allIds, (QStringList{QStringLiteral("editor.desktop"), QStringLiteral("removed.desktop"),
                                      QStringLiteral("vendor-added.desktop"), QStringLiteral("viewer.desktop")}));

        bool firstIsDefault = false;
        const QList<DesktopApp> forText = desktopAppsFor({QStringLiteral("text/plain")}, {apps}, {config}, &firstIsDefault);
        QStringList ids;
        for (const DesktopApp &a : forText)
            ids << a.id;
        QCOMPARE(ids, (QStringList{QStringLiteral("viewer.desktop"), QStringLiteral("vendor-added.desktop"),
                                   QStringLiteral("editor.desktop")}));
        QVERIFY(firstIsDefault);
        const QList<DesktopApp> forPng = desktopAppsFor({QStringLiteral("image/png")}, {apps}, {config}, &firstIsDefault);
        QCOMPARE(forPng.size(), 1);
        QVERIFY(!firstIsDefault);

        // %F: one command for all files; %u: one per file, as file URLs; %c the name.
        const QStringList files = {QStringLiteral("/tmp/a b.txt"), QStringLiteral("/tmp/c.txt")};
        DesktopApp editor = forText.at(2), viewer = forText.at(0), added = forText.at(1);
        QCOMPARE(desktopCommands(editor, files), (QList<QStringList>{{exe, QStringLiteral("--new"), files[0], files[1]}}));
        const QList<QStringList> v = desktopCommands(viewer, files);
        QCOMPARE(v.size(), 2);
        QCOMPARE(v[0], (QStringList{exe, QStringLiteral("--title=Viewer"), QUrl::fromLocalFile(files[0]).toString(QUrl::FullyEncoded)}));
        QVERIFY(v[0].last().contains(QStringLiteral("%20")));
        // No field code: the files go at the end.
        QCOMPARE(desktopCommands(added, files), (QList<QStringList>{{exe, files[0], files[1]}}));
        DesktopApp quoting;
        quoting.name = QStringLiteral("Q");
        quoting.icon = QStringLiteral("q-icon");
        quoting.exec = QStringLiteral("prog \"say \\\"hi\\\"\" 100%% %i %f");
        QCOMPARE(desktopCommands(quoting, {files[1]}),
                 (QList<QStringList>{{QStringLiteral("prog"), QStringLiteral("say \"hi\""), QStringLiteral("100%"),
                                      QStringLiteral("--icon"), QStringLiteral("q-icon"), files[1]}}));

        // Programs started from inside an AppImage do not get the bundle's libraries.
        const QByteArray oldLd = qgetenv("LD_LIBRARY_PATH");
        qputenv("APPDIR", "/tmp/.mount_usearch");
        qputenv("LD_LIBRARY_PATH", "/tmp/.mount_usearch/usr/lib:/usr/local/lib");
        const QStringList env = launchEnvironment();
        qunsetenv("APPDIR");
        if (oldLd.isNull())
            qunsetenv("LD_LIBRARY_PATH");
        else
            qputenv("LD_LIBRARY_PATH", oldLd);
        QVERIFY(env.contains(QStringLiteral("LD_LIBRARY_PATH=/usr/local/lib")));
        for (const QString &kv : env)
            QVERIFY2(!kv.startsWith(QStringLiteral("APPDIR=")) && !kv.contains(QStringLiteral(".mount_usearch")), qPrintable(kv));
    }

    // The real system list: whatever is installed, the entries are usable.
    void openWithSystemApps()
    {
        QTemporaryDir tmp;
        const QString file = tmp.path() + QStringLiteral("/sample.txt");
        makeFile(file, 1);
        const QList<OpenWithApp> apps = openWithApps(file);
        int defaults = 0;
        for (const OpenWithApp &a : apps) {
            QVERIFY(!a.name.isEmpty());
            QVERIFY(!a.id.isEmpty());
            defaults += a.isDefault ? 1 : 0;
        }
        QVERIFY(defaults <= 1);
        if (defaults == 1)
            QVERIFY(apps.first().isDefault);
        qInfo("%d apps for .txt on this system", int(apps.size()));
    }

};

QTEST_MAIN(TestGui)
#include "tst_gui.moc"
