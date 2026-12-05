// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/config.h"
#include "core/indexmanager.h"
#include "mainwindow.h"

#include <QApplication>
#include <QCommandLineParser>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("USearch"));
    QApplication::setApplicationName(QStringLiteral("USearch"));
    QApplication::setApplicationVersion(QStringLiteral(USEARCH_VERSION));

    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral("USearch - Universal Search"));
    p.addHelpOption();
    p.addVersionOption();
    QCommandLineOption root(QStringLiteral("root"), QStringLiteral("Index this folder instead of the saved settings (repeatable)."),
                            QStringLiteral("folder"));
    QCommandLineOption db(QStringLiteral("db"), QStringLiteral("Index file to use."), QStringLiteral("file"));
    QCommandLineOption fresh(QStringLiteral("fresh"), QStringLiteral("Ignore the saved index and scan from scratch."));
    p.addOptions({root, db, fresh});
    p.process(app);

    us::IndexConfig cfg = us::IndexConfig::load();
    if (p.isSet(root)) {
        cfg.roots = p.values(root);
        cfg.excludePaths.clear();
    }
    us::IndexManager manager;
    if (p.isSet(db))
        manager.setDatabasePath(p.value(db));
    else
        manager.setDatabasePath(us::defaultDatabasePath());
    manager.start(cfg, !p.isSet(fresh));

    MainWindow w(&manager);
    w.show();
    return app.exec();
}
