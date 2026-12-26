// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
//
// usearch-cli: the same index and query engine from a terminal.
//   usearch-cli --root ~/Music "*.flac size:>50mb"
//   usearch-cli "report ext:pdf"           (uses the GUI's settings and saved index)
#include "core/config.h"
#include "core/crypto.h"
#include "core/database.h"
#include "core/indexmanager.h"
#include "core/query.h"
#include "core/scanner.h"
#include "core/search.h"
#include "core/update.h"
#include "core/updater.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>

#include <cstdio>
#include <cstring>

#include <QFile>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace us;

int main(int argc, char **argv)
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8); // paths are printed as UTF-8
#endif
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("USearch"));
    QCoreApplication::setApplicationName(QStringLiteral("USearch"));
    QCoreApplication::setApplicationVersion(QStringLiteral(USEARCH_VERSION));

    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral("USearch command line search"));
    p.addHelpOption();
    p.addVersionOption();
    QCommandLineOption root(QStringLiteral("root"), QStringLiteral("Folder to index (repeatable). Without it the GUI's settings and saved index are used."), QStringLiteral("folder"));
    QCommandLineOption exclude(QStringLiteral("exclude"), QStringLiteral("Folder to skip (repeatable)."), QStringLiteral("folder"));
    QCommandLineOption excludeName(QStringLiteral("exclude-name"), QStringLiteral("Name pattern to skip, e.g. .git (repeatable)."), QStringLiteral("pattern"));
    QCommandLineOption db(QStringLiteral("db"), QStringLiteral("Index file to load/save."), QStringLiteral("file"));
    QCommandLineOption rescan(QStringLiteral("rescan"), QStringLiteral("Scan even if a saved index exists."));
    QCommandLineOption noMft(QStringLiteral("no-mft"), QStringLiteral("Windows: never read the NTFS master file table."));
    QCommandLineOption matchCase(QStringLiteral("case"), QStringLiteral("Match case."));
    QCommandLineOption matchPath(QStringLiteral("path"), QStringLiteral("Match against full paths."));
    QCommandLineOption regex(QStringLiteral("regex"), QStringLiteral("The query is a regular expression."));
    QCommandLineOption sort(QStringLiteral("sort"), QStringLiteral("name, path, size, date, type (extension) or kind (file type name)."), QStringLiteral("key"), QStringLiteral("name"));
    QCommandLineOption desc(QStringLiteral("desc"), QStringLiteral("Sort descending."));
    QCommandLineOption limit(QStringLiteral("limit"), QStringLiteral("Print at most N results."), QStringLiteral("N"), QStringLiteral("0"));
    QCommandLineOption count(QStringLiteral("count"), QStringLiteral("Print only the number of results."));
    QCommandLineOption stats(QStringLiteral("stats"), QStringLiteral("Print index and timing details to stderr."));
    QCommandLineOption pwStdin(QStringLiteral("password-stdin"), QStringLiteral("Read the master password for an encrypted index from the first line of stdin."));
    QCommandLineOption keyFile(QStringLiteral("key-file"), QStringLiteral("Key file for an encrypted index."), QStringLiteral("file"));
    QCommandLineOption in(QStringLiteral("in"),
                          QStringLiteral("Only find entries inside this indexed location or folder, e.g. C:\\, /home or a drive mounted at /media/me/USB (repeatable). Indexing is not affected."),
                          QStringLiteral("location"));
    QCommandLineOption benchUpdate(QStringLiteral("bench-update"), QStringLiteral("Time one live update (re-reading the first root folder) and exit."));
    QCommandLineOption checkUpdate(QStringLiteral("check-update"), QStringLiteral("Say whether a newer USearch is out, then exit."));
    QCommandLineOption doUpdate(QStringLiteral("update"),
                                QStringLiteral("Download, check and install the newest USearch for this copy, then exit "
                                               "(close the USearch window first)."));
    p.addOptions({root, exclude, excludeName, db, rescan, noMft, matchCase, matchPath, regex, sort, desc, limit, count, stats, in, benchUpdate, pwStdin, keyFile, checkUpdate, doUpdate});
    p.addPositionalArgument(QStringLiteral("query"), QStringLiteral("Search text (all arguments are joined)."));
    p.process(app);

    if (p.isSet(checkUpdate) || p.isSet(doUpdate)) {
        auto say = [](const QString &s) { std::printf("%s\n", s.toUtf8().constData()); };
        Updater up;
        say(QStringLiteral("USearch %1, %2").arg(currentVersion(), up.package().describe()));
        say(QStringLiteral("source: %1").arg(up.source()));
        QEventLoop loop;
        ReleaseInfo found;
        bool available = false;
        bool ok = false;
        QObject::connect(&up, &Updater::checkFinished, &loop,
                         [&](bool o, bool avail, const ReleaseInfo &info, const QString &msg) {
                             ok = o;
                             available = avail;
                             found = info;
                             say(msg);
                             loop.quit();
                         });
        up.check(true);
        loop.exec();
        if (!ok)
            return 2;
        if (!available || p.isSet(checkUpdate))
            return 0;
        if (!up.package().canInstall()) {
            say(QObject::tr("This is a development build: install the release package instead."));
            return 2;
        }
        say(QStringLiteral("downloading %1").arg(found.assetName));
        QObject::connect(&up, &Updater::downloadFinished, &loop, [&](bool o, const QString &msg) {
            ok = o;
            say(msg);
            loop.quit();
        });
        up.download(found);
        loop.exec();
        if (!ok)
            return 2;
        QString err;
        if (!up.launchInstall(QCoreApplication::applicationPid(), false, &err)) {
            say(err);
            return 2;
        }
        say(QStringLiteral("installing in the background once this exits (log: %1)").arg(up.logPath()));
        return 0;
    }

    IndexConfig cfg;
    if (p.isSet(root)) {
        cfg.roots = p.values(root);
        cfg.excludePaths = p.values(exclude);
        cfg.excludeNames = p.values(excludeName);
    } else {
        cfg = IndexConfig::load();
        cfg.excludePaths += p.values(exclude);
        cfg.excludeNames += p.values(excludeName);
    }
    if (p.isSet(noMft))
        cfg.useNtfsMft = false;
    cfg.watch = false;

    QString dbPath;
    if (p.isSet(db))
        dbPath = p.value(db);
    else if (!p.isSet(root))
        dbPath = defaultDatabasePath();

    QElapsedTimer timer;
    timer.start();
    IndexPtr ix;
    QString loadNote;
    MasterKeyPtr masterKey;
    if (!dbPath.isEmpty() && isEncryptedIndexFile(dbPath) && (p.isSet(pwStdin) || p.isSet(keyFile))) {
        QByteArray pw;
        if (p.isSet(pwStdin)) {
            char buf[1024] = {0};
            if (std::fgets(buf, sizeof(buf), stdin))
                pw = QByteArray(buf).trimmed();
            std::memset(buf, 0, sizeof(buf));
        }
        QByteArray kf;
        if (p.isSet(keyFile)) {
            QFile f(p.value(keyFile));
            if (!f.open(QIODevice::ReadOnly)) {
                std::fputs("cannot read key file\n", stderr);
                return 2;
            }
            kf = f.readAll();
        }
        QString kerr;
        masterKey = deriveMasterKey(pw, kf, dbPath, &kerr);
        wipe(pw);
        wipe(kf);
        if (!masterKey || !verifyMasterKey(dbPath, *masterKey)) {
            std::fputs("wrong password or key file\n", stderr);
            return 3;
        }
    }
    if (!dbPath.isEmpty() && !p.isSet(rescan)) {
        QString err;
        // A plain file is read in place: nothing is copied into memory.
        ix = loadIndex(dbPath, cfg.fingerprint(), &err, masterKey.get(), LoadMode::Mapped);
        loadNote = ix ? QStringLiteral("loaded %1").arg(dbPath) : QStringLiteral("not loaded (%1)").arg(err);
        if (!ix && p.isSet(stats))
            std::fprintf(stderr, "saved index %s, scanning instead\n", loadNote.toUtf8().constData());
    }
    if (!ix) {
        IndexManager m;
        m.setDatabasePath(dbPath);
        m.start(cfg, false);
        if (!m.waitIdle(24 * 3600 * 1000)) {
            std::fprintf(stderr, "scan did not finish\n");
            return 2;
        }
        ix = m.snapshot();
        if (p.isSet(stats))
            std::fprintf(stderr, "%s\n", m.scanNotes().toUtf8().constData());
    }
    if (!ix) {
        std::fprintf(stderr, "no index\n");
        return 2;
    }
    const qint64 indexMs = timer.elapsed();

    if (p.isSet(benchUpdate)) {
        std::atomic<bool> cancel{false};
        Scanner sc(cfg, &cancel);
        QElapsedTimer t;
        t.start();
        auto updated = applyRefresh(*ix, {{std::string(ix->name(ix->roots.at(0))), false}}, sc);
        std::printf("update of %zu entries: %lld ms\n", updated ? updated->size() : 0, (long long)t.elapsed());
        return 0;
    }

    const QString key = p.value(sort).toLower();
    SortKey k = SortKey::Name;
    if (key == QLatin1String("path"))
        k = SortKey::Path;
    else if (key == QLatin1String("size"))
        k = SortKey::Size;
    else if (key == QLatin1String("date") || key == QLatin1String("modified"))
        k = SortKey::Modified;
    else if (key == QLatin1String("type") || key == QLatin1String("ext"))
        k = SortKey::Type;
    else if (key == QLatin1String("kind"))
        k = SortKey::Kind;

    SearchOptions opt;
    opt.matchCase = p.isSet(matchCase);
    opt.matchPath = p.isSet(matchPath);
    opt.regex = p.isSet(regex);
    QString err;
    QueryPtr q = Query::parse(p.positionalArguments().join(QLatin1Char(' ')), opt, &err);
    if (!err.isEmpty())
        std::fprintf(stderr, "%s\n", err.toUtf8().constData());
    std::vector<uint8_t> within;
    if (p.isSet(in)) {
        std::vector<std::string> locs;
        for (const QString &l : p.values(in)) {
            const std::string want = normalizePath(l);
            if (!isIndexedLocation(*ix, want)) {
                std::fprintf(stderr, "not an indexed location or folder: %s (indexed:", want.c_str());
                for (uint32_t r : ix->roots)
                    std::fprintf(stderr, " %s", std::string(ix->name(r)).c_str());
                std::fprintf(stderr, ")\n");
                return 2;
            }
            locs.push_back(want);
        }
        within = entriesUnder(*ix, locs);
    }
    const SearchResult r = runSearch(ix, *q, k, p.isSet(desc), {}, 0, nullptr, p.isSet(in) ? &within : nullptr);

    if (p.isSet(stats)) {
        std::fprintf(stderr, "index: %zu entries (%llu files, %llu folders) in %lld ms %s\n",
                     ix->size(), (unsigned long long)ix->fileCount, (unsigned long long)ix->folderCount,
                     (long long)indexMs, loadNote.toUtf8().constData());
        std::fprintf(stderr, "search: %zu results in %.2f ms, query %s\n", r.ids.size(), r.ms,
                     q->describe().c_str());
        std::fprintf(stderr, "index data: %.1f MB, %s\n", double(ix->dataBytes()) / 1e6,
                     ix->isMapped() ? "read in place from the file" : "in memory");
        if (q->dupeMode())
            std::fprintf(stderr, "duplicates: %zu sets, %s in extra copies\n", r.groups,
                         formatSize(r.extraCopyBytes).toUtf8().constData());
    }
    if (p.isSet(count)) {
        std::printf("%zu\n", r.ids.size());
        return 0;
    }
    const size_t max = p.value(limit).toULongLong();
    size_t printed = 0;
    std::string line;
    for (size_t k = 0; k < r.ids.size(); ++k) {
        const uint32_t id = r.ids[k];
        if (max && printed >= max)
            break;
        line.clear();
        if (k > 0 && !r.group.empty() && r.group[k] != r.group[k - 1])
            line.push_back('\n'); // a blank line between duplicate sets
        ix->appendPath(id, line, false);
        line.push_back('\n');
        std::fwrite(line.data(), 1, line.size(), stdout);
        ++printed;
    }
    return 0;
}
