// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/config.h"
#include "core/indexmanager.h"
#include "core/platform.h"
#include "elevate.h"
#include "mainwindow.h"
#include "securitydialogs.h"
#include "theme.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("USearch"));
    QApplication::setApplicationName(QStringLiteral("USearch"));
    QApplication::setApplicationVersion(QStringLiteral(USEARCH_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("usearch")); // Wayland/Linux matches usearch.desktop
    QIcon icon;
    for (int size : {16, 24, 32, 48, 64, 128, 256, 512})
        icon.addFile(QStringLiteral(":/icons/usearch-%1.png").arg(size), QSize(size, size));
    QApplication::setWindowIcon(icon);

    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral("USearch - Universal Search"));
    p.addHelpOption();
    p.addVersionOption();
    QCommandLineOption root(QStringLiteral("root"), QStringLiteral("Index this folder instead of the saved settings (repeatable)."),
                            QStringLiteral("folder"));
    QCommandLineOption db(QStringLiteral("db"), QStringLiteral("Index file to use."), QStringLiteral("file"));
    QCommandLineOption fresh(QStringLiteral("fresh"), QStringLiteral("Ignore the saved index and scan from scratch."));
    p.addOptions({root, db, fresh});
    QCommandLineOption noElevate(QStringLiteral("no-elevate"), QStringLiteral("Do not restart as administrator even if set to."));
    p.addOption(noElevate);
    p.process(app);

    if (alwaysRunAsAdmin() && !us::isElevated() && !p.isSet(noElevate)) {
        QStringList args = QCoreApplication::arguments().mid(1);
        args << QStringLiteral("--no-elevate"); // never loop if elevation does not stick
        if (relaunchElevated(args))
            return 0;
    }
    applyTheme(savedTheme());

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

    // Privacy: forget-on-restart, or a KeePass-style unlock before anything loads.
    us::PrivacyConfig privacy = us::PrivacyConfig::load();
    bool loadSaved = !p.isSet(fresh);
    if (privacy.forgetOnRestart) {
        manager.setPersistence(us::IndexManager::Persistence::None); // shreds leftovers
        loadSaved = false;
    } else if (privacy.encrypt) {
        manager.setPersistence(us::IndexManager::Persistence::Encrypted);
        if (us::isEncryptedIndexFile(manager.databasePath())) {
            UnlockDialog d(manager.databasePath(), privacy.keyFile);
            if (d.exec() != QDialog::Accepted)
                return 0;
            privacy.keyFile = d.keyFile();
            privacy.save();
            manager.setMasterKey(d.key());
            loadSaved = loadSaved && !d.skipped();
        } else {
            // Encryption is on but there is no encrypted file yet (first run, or it was
            // forgotten): choose the password the new file will use.
            SetPasswordDialog d(privacy.keyFile, us::KdfStrength(privacy.kdfStrength));
            d.setWindowTitle(QObject::tr("Master password for the new encrypted index"));
            if (d.exec() == QDialog::Accepted) {
                privacy.keyFile = d.keyFile();
                privacy.save();
                manager.setMasterKey(d.key());
            }
            loadSaved = false;
        }
    }
    manager.start(cfg, loadSaved);

    MainWindow w(&manager);
    w.show();
    const int rc = app.exec();
    if (us::PrivacyConfig::load().forgetOnRestart)
        manager.forgetSaved(); // nothing may survive the session
    return rc;
}
