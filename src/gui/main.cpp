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
#include <QLineEdit>
#include <QScreen>
#include <QTimer>
#include <QToolButton>

// Dialogs shown before the main window: in the middle of the main (primary) monitor.
static void centerOnPrimaryScreen(QWidget *w)
{
    if (const QScreen *screen = QGuiApplication::primaryScreen()) {
        w->adjustSize();
        w->move(screen->availableGeometry().center() - w->rect().center());
    }
}

int main(int argc, char **argv)
{
#ifdef USEARCH_PREFER_XCB
    // The Linux release packages bring a Qt with only the xcb (X11) platform: on Wayland
    // desktops it runs through XWayland. Chosen here, and not left in the environment, so
    // programs opened from USearch start the usual way.
    const bool chooseXcb = qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM");
    if (chooseXcb)
        qputenv("QT_QPA_PLATFORM", "xcb");
#endif
    QApplication app(argc, argv);
#ifdef USEARCH_PREFER_XCB
    if (chooseXcb)
        qunsetenv("QT_QPA_PLATFORM");
#endif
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
    QCommandLineOption search(QStringLiteral("search"), QStringLiteral("Start with this search typed in."), QStringLiteral("text"));
    QCommandLineOption profile(QStringLiteral("profile"),
                               QStringLiteral("Use separate settings and a separate saved index under this name."),
                               QStringLiteral("name"));
    QCommandLineOption shot(QStringLiteral("screenshot"),
                            QStringLiteral("Save a picture of the window to this PNG once indexing is done, then quit (docs)."),
                            QStringLiteral("file"));
    QCommandLineOption shotDupes(QStringLiteral("screenshot-content-check"),
                                 QStringLiteral("With --screenshot: run the duplicate content check first."));
    p.addOptions({search, profile, shot, shotDupes});
    p.process(app);
    if (p.isSet(profile) && !p.value(profile).trimmed().isEmpty())
        QApplication::setApplicationName(QStringLiteral("USearch-") + p.value(profile).trimmed());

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

    // Memory limit: above it a plain saved index is read in place from its file.
    manager.setMemoryLimitMiB(us::loadMemoryLimitMiB());

    // Privacy: forget-on-restart, or a KeePass-style unlock before anything loads.
    us::PrivacyConfig privacy = us::PrivacyConfig::load();
    manager.setCipher(us::Cipher(privacy.cipher));
    bool loadSaved = !p.isSet(fresh);
    if (privacy.forgetOnRestart) {
        manager.setPersistence(us::IndexManager::Persistence::None); // shreds leftovers
        loadSaved = false;
    } else if (privacy.encrypt) {
        manager.setPersistence(us::IndexManager::Persistence::Encrypted);
        if (us::isEncryptedIndexFile(manager.databasePath())) {
            UnlockDialog d(manager.databasePath(), privacy.keyFile);
            centerOnPrimaryScreen(&d);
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
            centerOnPrimaryScreen(&d);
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
    if (p.isSet(search))
        w.searchEdit()->setText(p.value(search));
    w.show();
    if (p.isSet(shot)) {
        // For the README: wait until the scan is done and the results are shown, then
        // save the window (only its own pixels, nothing else on the screen) and quit.
        const QString file = p.value(shot);
        // Documentation pictures: leave out the "restart as administrator" offer.
        for (QToolButton *b : w.findChildren<QToolButton *>()) {
            if (b->text().startsWith(QChar(0x26A1)))
                b->hide();
        }
        const bool check = p.isSet(shotDupes);
        auto *poll = new QTimer(&w);
        QObject::connect(poll, &QTimer::timeout, &w, [&w, &manager, poll, file, check] {
            if (manager.state() != us::IndexManager::State::Idle || !manager.snapshot())
                return;
            poll->stop();
            QTimer::singleShot(800, &w, [&w, file, check] {
                if (check)
                    w.runContentCheck(false);
                QTimer::singleShot(300, &w, [&w, file] {
                    w.grab().save(file);
                    w.close();
                });
            });
        });
        poll->start(200);
    }
    const int rc = app.exec();
    if (us::PrivacyConfig::load().forgetOnRestart)
        manager.forgetSaved(); // nothing may survive the session
    return rc;
}
