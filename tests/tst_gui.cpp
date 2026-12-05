// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
// Main window smoke test (runs with QT_QPA_PLATFORM=offscreen in CI).
#include "testutil.h"

#include "core/indexmanager.h"
#include "gui/mainwindow.h"
#include "gui/resultmodel.h"
#include "gui/theme.h"

#include <QApplication>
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
