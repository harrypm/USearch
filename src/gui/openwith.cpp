// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "openwith.h"

#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMimeDatabase>
#include <QProcess>
#include <QPushButton>
#include <QSet>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <shellapi.h>
#endif
#ifdef __APPLE__
#include <CoreServices/CoreServices.h>
#endif

namespace us {

// ---------------------------------------------------------------- environment

QStringList launchEnvironment()
{
    QStringList env = QProcess::systemEnvironment();
    const QString appdir = qEnvironmentVariable("APPDIR");
    if (appdir.isEmpty())
        return env;
    static const QSet<QString> drop = {QStringLiteral("APPDIR"), QStringLiteral("APPIMAGE"), QStringLiteral("ARGV0"),
                                       QStringLiteral("OWD")};
    QStringList out;
    for (const QString &kv : env) {
        const int eq = kv.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString key = kv.left(eq);
        if (drop.contains(key))
            continue;
        const QString value = kv.mid(eq + 1);
        if (!value.contains(appdir)) {
            out << kv;
            continue;
        }
        // A list of paths: keep the entries outside the bundle.
        QStringList keep;
        for (const QString &part : value.split(QLatin1Char(':'))) {
            if (!part.startsWith(appdir))
                keep << part;
        }
        if (!keep.join(QString()).isEmpty())
            out << key + QLatin1Char('=') + keep.join(QLatin1Char(':'));
    }
    return out;
}

namespace {

[[maybe_unused]] bool startDetached(const QString &program, const QStringList &args, QString *error)
{
    QProcess p;
    p.setProgram(program);
    p.setArguments(args);
    p.setEnvironment(launchEnvironment());
    p.setWorkingDirectory(QDir::homePath());
    if (p.startDetached())
        return true;
    if (error)
        *error = QObject::tr("could not start %1").arg(program);
    return false;
}

} // namespace

// ---------------------------------------------------------------- .desktop files

namespace {

// Key-file value escapes: \s \n \t \r \\ (the Exec quoting comes later).
QString unescapeValue(const QString &v)
{
    QString out;
    out.reserve(v.size());
    for (int i = 0; i < v.size(); ++i) {
        const QChar c = v.at(i);
        if (c == QLatin1Char('\\') && i + 1 < v.size()) {
            const QChar n = v.at(++i);
            if (n == QLatin1Char('s'))
                out += QLatin1Char(' ');
            else if (n == QLatin1Char('n'))
                out += QLatin1Char('\n');
            else if (n == QLatin1Char('t'))
                out += QLatin1Char('\t');
            else if (n == QLatin1Char('r'))
                out += QLatin1Char('\r');
            else
                out += n;
        } else {
            out += c;
        }
    }
    return out;
}

QStringList splitList(const QString &v)
{
    QStringList out;
    for (const QString &s : v.split(QLatin1Char(';'))) {
        const QString t = s.trimmed();
        if (!t.isEmpty())
            out << t;
    }
    return out;
}

// Exec quoting (Desktop Entry spec, "The Exec key"): double quotes group, and inside
// them a backslash escapes the next character.
QStringList splitExec(const QString &exec)
{
    QStringList args;
    QString cur;
    bool quoted = false, have = false;
    for (int i = 0; i < exec.size(); ++i) {
        const QChar c = exec.at(i);
        if (quoted) {
            if (c == QLatin1Char('\\') && i + 1 < exec.size())
                cur += exec.at(++i);
            else if (c == QLatin1Char('"'))
                quoted = false;
            else
                cur += c;
        } else if (c == QLatin1Char('"')) {
            quoted = have = true;
        } else if (c.isSpace()) {
            if (have) {
                args << cur;
                cur.clear();
                have = false;
            }
        } else {
            cur += c;
            have = true;
        }
    }
    if (have)
        args << cur;
    return args;
}

bool programExists(const QString &program)
{
    if (program.isEmpty())
        return false;
    if (QDir::isAbsolutePath(program))
        return QFileInfo(program).isExecutable();
    return !QStandardPaths::findExecutable(program).isEmpty();
}

} // namespace

bool readDesktopFile(const QString &file, const QString &id, DesktopApp *out)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    QTextStream in(&f);
    in.setEncoding(QStringConverter::Utf8);
    const QLocale loc;
    const QString lang = loc.name();                    // de_DE
    const QString shortLang = lang.section(QLatin1Char('_'), 0, 0); // de
    bool inEntry = false;
    QString type, name, nameLang, nameShort, exec, icon, tryExec, mime;
    bool hidden = false, terminal = false;
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        if (line.startsWith(QLatin1Char('['))) {
            inEntry = line == QLatin1String("[Desktop Entry]");
            continue;
        }
        if (!inEntry)
            continue;
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString key = line.left(eq).trimmed();
        const QString value = unescapeValue(line.mid(eq + 1).trimmed());
        if (key == QLatin1String("Type"))
            type = value;
        else if (key == QLatin1String("Name"))
            name = value;
        else if (key == QStringLiteral("Name[%1]").arg(lang))
            nameLang = value;
        else if (key == QStringLiteral("Name[%1]").arg(shortLang))
            nameShort = value;
        else if (key == QLatin1String("Exec"))
            exec = value;
        else if (key == QLatin1String("TryExec"))
            tryExec = value;
        else if (key == QLatin1String("Icon"))
            icon = value;
        else if (key == QLatin1String("MimeType"))
            mime = value;
        else if (key == QLatin1String("Hidden"))
            hidden = value == QLatin1String("true");
        else if (key == QLatin1String("Terminal"))
            terminal = value == QLatin1String("true");
    }
    if (type != QLatin1String("Application") || hidden || exec.isEmpty() || name.isEmpty())
        return false;
    if (!tryExec.isEmpty() && !programExists(tryExec))
        return false;
    const QStringList args = splitExec(exec);
    if (args.isEmpty() || !programExists(args.first()))
        return false;
    out->id = id;
    out->file = file;
    out->name = !nameLang.isEmpty() ? nameLang : !nameShort.isEmpty() ? nameShort : name;
    out->exec = exec;
    out->icon = icon;
    out->mimeTypes = splitList(mime);
    out->terminal = terminal;
    return true;
}

QList<DesktopApp> allDesktopApps(const QStringList &appDirs)
{
    // Reading a few hundred small files each time the menu opens is cheap, but not free:
    // keep the list until a directory changes.
    struct Cache {
        QStringList dirs;
        QList<qint64> stamps;
        QList<DesktopApp> apps;
    };
    static Cache cache;
    QList<qint64> stamps;
    for (const QString &d : appDirs)
        stamps << QFileInfo(d).lastModified().toMSecsSinceEpoch();
    if (cache.dirs == appDirs && cache.stamps == stamps)
        return cache.apps;

    QList<DesktopApp> apps;
    QSet<QString> seen;
    for (const QString &dir : appDirs) {
        QDirIterator it(dir, {QStringLiteral("*.desktop")}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString file = it.next();
            // The desktop id: the path below the directory with / turned into -.
            const QString id = QDir(dir).relativeFilePath(file).replace(QLatin1Char('/'), QLatin1Char('-'));
            if (seen.contains(id))
                continue;
            seen.insert(id);
            DesktopApp app;
            if (readDesktopFile(file, id, &app))
                apps << app;
        }
    }
    std::sort(apps.begin(), apps.end(), [](const DesktopApp &a, const DesktopApp &b) {
        return QString::localeAwareCompare(a.name, b.name) < 0;
    });
    cache = {appDirs, stamps, apps};
    return apps;
}

QList<DesktopApp> desktopAppsFor(const QStringList &mimeTypes, const QStringList &appDirs, const QStringList &configDirs,
                                 bool *firstIsDefault)
{
    const QList<DesktopApp> all = allDesktopApps(appDirs);
    QHash<QString, int> byId;
    for (int i = 0; i < all.size(); ++i)
        byId.insert(all[i].id, i);

    // mimeapps.list files, most important first: per desktop then plain, config before data.
    QStringList lists;
    QStringList desktops;
    for (const QString &d : qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(QLatin1Char(':'), Qt::SkipEmptyParts))
        desktops << d.toLower();
    for (const QString &dir : configDirs + appDirs) {
        for (const QString &d : desktops)
            lists << dir + QLatin1Char('/') + d + QStringLiteral("-mimeapps.list");
        lists << dir + QStringLiteral("/mimeapps.list");
    }
    QHash<QString, QString> defaults;      // mime -> first default seen
    QHash<QString, QStringList> added;     // mime -> ids, in order
    QHash<QString, QSet<QString>> removed; // mime -> ids
    const QSet<QString> wanted(mimeTypes.begin(), mimeTypes.end());
    for (const QString &list : lists) {
        QFile f(list);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        QTextStream in(&f);
        QString group;
        while (!in.atEnd()) {
            const QString line = in.readLine().trimmed();
            if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
                continue;
            if (line.startsWith(QLatin1Char('['))) {
                group = line;
                continue;
            }
            const int eq = line.indexOf(QLatin1Char('='));
            if (eq <= 0)
                continue;
            const QString mime = line.left(eq).trimmed();
            if (!wanted.contains(mime))
                continue;
            const QStringList ids = splitList(line.mid(eq + 1));
            if (group == QLatin1String("[Default Applications]")) {
                if (!defaults.contains(mime)) {
                    for (const QString &id : ids) {
                        if (byId.contains(id) && !removed.value(mime).contains(id)) {
                            defaults.insert(mime, id);
                            break;
                        }
                    }
                }
            } else if (group == QLatin1String("[Added Associations]")) {
                for (const QString &id : ids) {
                    if (!removed.value(mime).contains(id) && !added[mime].contains(id))
                        added[mime] << id;
                }
            } else if (group == QLatin1String("[Removed Associations]")) {
                for (const QString &id : ids)
                    removed[mime].insert(id);
            }
        }
    }

    QStringList order;
    auto take = [&](const QString &id, const QString &mime) {
        if (byId.contains(id) && !order.contains(id) && !removed.value(mime).contains(id))
            order << id;
    };
    for (const QString &m : mimeTypes) {
        if (defaults.contains(m)) {
            take(defaults.value(m), m);
            break;
        }
    }
    const int defaultCount = int(order.size());
    for (const QString &m : mimeTypes) {
        for (const QString &id : added.value(m))
            take(id, m);
        for (const DesktopApp &a : all) {
            if (a.mimeTypes.contains(m))
                take(a.id, m);
        }
    }
    QList<DesktopApp> out;
    for (const QString &id : order)
        out << all[byId.value(id)];
    if (firstIsDefault)
        *firstIsDefault = defaultCount > 0;
    return out;
}

QList<QStringList> desktopCommands(const DesktopApp &app, const QStringList &paths)
{
    const QStringList args = splitExec(app.exec);
    bool all = false, single = false;
    for (const QString &a : args) {
        if (a.contains(QLatin1String("%F")) || a.contains(QLatin1String("%U")))
            all = true;
        else if (a.contains(QLatin1String("%f")) || a.contains(QLatin1String("%u")))
            single = true;
    }
    auto url = [](const QString &p) { return QUrl::fromLocalFile(p).toString(QUrl::FullyEncoded); };
    auto build = [&](const QStringList &files) {
        QStringList cmd;
        bool usedFiles = false;
        for (const QString &a : args) {
            if (a == QLatin1String("%F")) {
                cmd << files;
                usedFiles = true;
                continue;
            }
            if (a == QLatin1String("%U")) {
                for (const QString &f : files)
                    cmd << url(f);
                usedFiles = true;
                continue;
            }
            if (a == QLatin1String("%i")) {
                if (!app.icon.isEmpty())
                    cmd << QStringLiteral("--icon") << app.icon;
                continue;
            }
            QString out;
            bool dropped = false;
            for (int i = 0; i < a.size(); ++i) {
                if (a.at(i) != QLatin1Char('%') || i + 1 >= a.size()) {
                    out += a.at(i);
                    continue;
                }
                const QChar code = a.at(++i);
                switch (code.toLatin1()) {
                case '%': out += QLatin1Char('%'); break;
                case 'f': out += files.value(0); usedFiles = true; break;
                case 'u': out += files.isEmpty() ? QString() : url(files.first()); usedFiles = true; break;
                case 'F': out += files.join(QLatin1Char(' ')); usedFiles = true; break;
                case 'U': out += files.isEmpty() ? QString() : url(files.first()); usedFiles = true; break;
                case 'c': out += app.name; break;
                case 'k': out += app.file; break;
                default: dropped = a.size() == 2; break; // %d %D %n %N %v %m and unknown ones
                }
            }
            if (!dropped && !out.isEmpty())
                cmd << out;
        }
        // No field code: the files go at the end (as GIO does).
        if (!usedFiles)
            cmd << files;
        return cmd;
    };
    QList<QStringList> out;
    if (single && !all) {
        for (const QString &p : paths)
            out << build({p});
    } else {
        out << build(paths);
    }
    return out;
}

namespace {

[[maybe_unused]] QIcon desktopIcon(const QString &icon)
{
    if (icon.isEmpty())
        return {};
    if (QDir::isAbsolutePath(icon))
        return QIcon(icon);
    return QIcon::fromTheme(icon);
}

// A terminal for Terminal=true apps: the first one found.
[[maybe_unused]] QStringList terminalPrefix()
{
    static const QList<QStringList> terminals = {
        {QStringLiteral("xdg-terminal-exec")},
        {QStringLiteral("x-terminal-emulator"), QStringLiteral("-e")},
        {QStringLiteral("kgx"), QStringLiteral("--")},
        {QStringLiteral("gnome-terminal"), QStringLiteral("--")},
        {QStringLiteral("konsole"), QStringLiteral("-e")},
        {QStringLiteral("xfce4-terminal"), QStringLiteral("-x")},
        {QStringLiteral("alacritty"), QStringLiteral("-e")},
        {QStringLiteral("kitty")},
        {QStringLiteral("xterm"), QStringLiteral("-e")},
    };
    for (const QStringList &t : terminals) {
        if (programExists(t.first()))
            return t;
    }
    return {};
}

[[maybe_unused]] bool launchDesktopApp(const DesktopApp &app, const QStringList &paths, QString *error)
{
    QStringList prefix;
    if (app.terminal) {
        prefix = terminalPrefix();
        if (prefix.isEmpty()) {
            if (error)
                *error = QObject::tr("%1 runs in a terminal, and no terminal program was found").arg(app.name);
            return false;
        }
    }
    for (QStringList cmd : desktopCommands(app, paths)) {
        cmd = prefix + cmd;
        if (cmd.isEmpty())
            continue;
        const QString program = cmd.takeFirst();
        if (!startDetached(program, cmd, error))
            return false;
    }
    return true;
}

[[maybe_unused]] QStringList appDirs()
{
    return QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation);
}

[[maybe_unused]] QStringList configDirs()
{
    return QStandardPaths::standardLocations(QStandardPaths::GenericConfigLocation);
}

[[maybe_unused]] QStringList mimeTypesOf(const QString &path)
{
    const QMimeDatabase db;
    const QMimeType t = QFileInfo(path).isDir() ? db.mimeTypeForName(QStringLiteral("inode/directory"))
                                                : db.mimeTypeForFile(path);
    QStringList out{t.name()};
    out << t.aliases();
    for (const QString &a : t.allAncestors()) {
        // Every file "is" application/octet-stream; offering hex editors for all of them
        // is noise, so that one only counts when it is the type itself.
        if (a != QLatin1String("application/octet-stream") && !out.contains(a))
            out << a;
    }
    return out;
}

#ifdef __APPLE__
QString fromCFUrl(CFURLRef url)
{
    CFStringRef s = CFURLCopyFileSystemPath(url, kCFURLPOSIXPathStyle);
    const QString out = QString::fromCFString(s);
    CFRelease(s);
    return out;
}

QStringList macAllApps()
{
    QStringList out;
    const QStringList dirs = {QStringLiteral("/Applications"), QStringLiteral("/Applications/Utilities"),
                              QStringLiteral("/System/Applications"), QStringLiteral("/System/Applications/Utilities"),
                              QDir::homePath() + QStringLiteral("/Applications")};
    for (const QString &d : dirs) {
        for (const QFileInfo &fi : QDir(d).entryInfoList({QStringLiteral("*.app")}, QDir::Dirs | QDir::NoDotAndDotDot))
            out << fi.absoluteFilePath();
    }
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return QString::localeAwareCompare(QFileInfo(a).completeBaseName(), QFileInfo(b).completeBaseName()) < 0;
    });
    return out;
}
#endif

#ifdef _WIN32
QIcon iconFromLocation(const wchar_t *location, int index)
{
    if (!location || !*location)
        return {};
    if (location[0] == L'@') {
        // A packaged app: "@{Package?ms-resource://…}" resolves to its logo file.
        wchar_t buf[MAX_PATH] = {};
        if (SUCCEEDED(SHLoadIndirectString(location, buf, MAX_PATH, nullptr)))
            return QIcon(QString::fromWCharArray(buf));
        return {};
    }
    HICON large = nullptr, small = nullptr;
    if (ExtractIconExW(location, index, &large, &small, 1) == 0)
        return {};
    QIcon icon;
    for (HICON h : {small, large}) {
        if (h) {
            const QImage img = QImage::fromHICON(h);
            if (!img.isNull())
                icon.addPixmap(QPixmap::fromImage(img));
            DestroyIcon(h);
        }
    }
    return icon;
}

template <class F>
void forEachHandler(const QString &path, F &&f)
{
    const QFileInfo fi(path);
    if (fi.isDir() || fi.suffix().isEmpty())
        return;
    const QString ext = QLatin1Char('.') + fi.suffix();
    IEnumAssocHandlers *en = nullptr;
    if (FAILED(SHAssocEnumHandlers(reinterpret_cast<LPCWSTR>(ext.utf16()), ASSOC_FILTER_RECOMMENDED, &en)) || !en)
        return;
    IAssocHandler *h = nullptr;
    ULONG got = 0;
    bool more = true;
    while (more && en->Next(1, &h, &got) == S_OK && got == 1) {
        more = f(h);
        h->Release();
    }
    en->Release();
}

QString handlerName(IAssocHandler *h)
{
    LPWSTR name = nullptr;
    if (FAILED(h->GetName(&name)) || !name)
        return QString();
    const QString out = QString::fromWCharArray(name);
    CoTaskMemFree(name);
    return out;
}
#endif

// The list of every app (Linux, macOS) with a filter box and "Browse…".
class ChooseAppDialog : public QDialog
{
public:
    ChooseAppDialog(const QStringList &paths, QWidget *parent) : QDialog(parent), m_paths(paths)
    {
        setWindowTitle(tr("Open with"));
        auto *lay = new QVBoxLayout(this);
        const QString what = paths.size() == 1 ? QFileInfo(paths.first()).fileName()
                                               : tr("%1 items").arg(paths.size());
        lay->addWidget(new QLabel(tr("Open %1 with:").arg(what), this));
        m_filter = new QLineEdit(this);
        m_filter->setPlaceholderText(tr("Filter"));
        m_filter->setClearButtonEnabled(true);
        lay->addWidget(m_filter);
        m_list = new QListWidget(this);
        m_list->setIconSize(QSize(24, 24));
        lay->addWidget(m_list, 1);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel, this);
        QPushButton *browse = buttons->addButton(tr("&Browse…"), QDialogButtonBox::ActionRole);
        lay->addWidget(buttons);
        resize(420, 520);
#ifdef __APPLE__
        const QFileIconProvider icons;
        for (const QString &app : macAllApps()) {
            auto *item = new QListWidgetItem(icons.icon(QFileInfo(app)), QFileInfo(app).completeBaseName(), m_list);
            item->setData(Qt::UserRole, app);
        }
#else
        for (const DesktopApp &a : allDesktopApps(appDirs())) {
            auto *item = new QListWidgetItem(desktopIcon(a.icon), a.name, m_list);
            item->setData(Qt::UserRole, a.file);
        }
#endif
        if (m_list->count() > 0)
            m_list->setCurrentRow(0);
        connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &t) {
            QListWidgetItem *first = nullptr;
            for (int i = 0; i < m_list->count(); ++i) {
                QListWidgetItem *item = m_list->item(i);
                const bool show = item->text().contains(t, Qt::CaseInsensitive);
                item->setHidden(!show);
                if (show && !first)
                    first = item;
            }
            m_list->setCurrentItem(first);
        });
        connect(m_list, &QListWidget::itemActivated, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(browse, &QPushButton::clicked, this, [this] {
#ifdef __APPLE__
            const QString app = QFileDialog::getOpenFileName(this, tr("Choose an app"), QStringLiteral("/Applications"),
                                                             tr("Applications (*.app)"));
#else
            const QString app = QFileDialog::getOpenFileName(this, tr("Choose a program"), QStringLiteral("/usr/bin"));
#endif
            if (!app.isEmpty()) {
                m_browsed = app;
                accept();
            }
        });
        m_filter->setFocus();
    }

    bool launch(QString *error) const
    {
        if (!m_browsed.isEmpty()) {
#ifdef __APPLE__
            return startDetached(QStringLiteral("open"), QStringList{QStringLiteral("-a"), m_browsed} + m_paths, error);
#else
            return startDetached(m_browsed, m_paths, error);
#endif
        }
        QListWidgetItem *item = m_list->currentItem();
        if (!item)
            return true;
        const QString id = item->data(Qt::UserRole).toString();
#ifdef __APPLE__
        return startDetached(QStringLiteral("open"), QStringList{QStringLiteral("-a"), id} + m_paths, error);
#else
        DesktopApp app;
        if (!readDesktopFile(id, QFileInfo(id).fileName(), &app)) {
            if (error)
                *error = QObject::tr("%1 cannot be started").arg(item->text());
            return false;
        }
        return launchDesktopApp(app, m_paths, error);
#endif
    }

private:
    QStringList m_paths;
    QLineEdit *m_filter;
    QListWidget *m_list;
    QString m_browsed;
};

} // namespace

// ---------------------------------------------------------------- public API

QList<OpenWithApp> openWithApps(const QString &path)
{
    QList<OpenWithApp> out;
#if defined(_WIN32)
    wchar_t def[MAX_PATH] = {};
    DWORD defLen = MAX_PATH;
    const QFileInfo fi(path);
    const QString ext = QLatin1Char('.') + fi.suffix();
    QString defaultExe;
    if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, reinterpret_cast<LPCWSTR>(ext.utf16()), nullptr,
                                    def, &defLen)))
        defaultExe = QString::fromWCharArray(def);
    forEachHandler(path, [&](IAssocHandler *h) {
        OpenWithApp app;
        app.id = handlerName(h);
        LPWSTR ui = nullptr;
        if (SUCCEEDED(h->GetUIName(&ui)) && ui) {
            app.name = QString::fromWCharArray(ui);
            CoTaskMemFree(ui);
        }
        LPWSTR iconPath = nullptr;
        int index = 0;
        if (SUCCEEDED(h->GetIconLocation(&iconPath, &index)) && iconPath) {
            app.icon = iconFromLocation(iconPath, index);
            CoTaskMemFree(iconPath);
        }
        if (app.name.isEmpty())
            app.name = QFileInfo(app.id).completeBaseName();
        app.isDefault = !defaultExe.isEmpty() && app.id.compare(defaultExe, Qt::CaseInsensitive) == 0;
        if (!app.id.isEmpty())
            out << app;
        return true;
    });
#elif defined(__APPLE__)
    CFStringRef cfPath = path.toCFString();
    CFURLRef url = CFURLCreateWithFileSystemPath(nullptr, cfPath, kCFURLPOSIXPathStyle, QFileInfo(path).isDir());
    CFRelease(cfPath);
    if (!url)
        return out;
    QString defaultApp;
    if (CFURLRef def = LSCopyDefaultApplicationURLForURL(url, kLSRolesAll, nullptr)) {
        defaultApp = fromCFUrl(def);
        CFRelease(def);
    }
    QSet<QString> seen;
    const QFileIconProvider icons;
    if (CFArrayRef apps = LSCopyApplicationURLsForURL(url, kLSRolesAll)) {
        for (CFIndex i = 0; i < CFArrayGetCount(apps); ++i) {
            const QString app = fromCFUrl(static_cast<CFURLRef>(CFArrayGetValueAtIndex(apps, i)));
            const QString name = QFileInfo(app).completeBaseName();
            if (app.isEmpty() || seen.contains(name))
                continue;
            seen.insert(name);
            out << OpenWithApp{name, icons.icon(QFileInfo(app)), app, app == defaultApp};
        }
        CFRelease(apps);
    }
    CFRelease(url);
#else
    bool firstIsDefault = false;
    for (const DesktopApp &a : desktopAppsFor(mimeTypesOf(path), appDirs(), configDirs(), &firstIsDefault)) {
        out << OpenWithApp{a.name, desktopIcon(a.icon), a.file, firstIsDefault && out.isEmpty()};
    }
#endif
    std::stable_sort(out.begin(), out.end(), [](const OpenWithApp &a, const OpenWithApp &b) {
        return a.isDefault && !b.isDefault;
    });
    return out;
}

bool openWithApp(const OpenWithApp &app, const QStringList &paths, QString *error)
{
#if defined(_WIN32)
    for (const QString &p : paths) {
        bool done = false;
        HRESULT hr = E_FAIL;
        forEachHandler(p, [&](IAssocHandler *h) {
            if (handlerName(h).compare(app.id, Qt::CaseInsensitive) != 0)
                return true;
            IShellItem *item = nullptr;
            hr = SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(p).utf16()), nullptr,
                                             IID_PPV_ARGS(&item));
            if (SUCCEEDED(hr)) {
                IDataObject *data = nullptr;
                hr = item->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data));
                if (SUCCEEDED(hr)) {
                    hr = h->Invoke(data);
                    data->Release();
                }
                item->Release();
            }
            done = true;
            return false;
        });
        if (!done) {
            // Not a handler for this one's type (mixed selection): ask Windows to pick.
            const auto r = reinterpret_cast<quintptr>(ShellExecuteW(
                nullptr, nullptr, reinterpret_cast<LPCWSTR>(app.id.utf16()),
                reinterpret_cast<LPCWSTR>((QLatin1Char('"') + QDir::toNativeSeparators(p) + QLatin1Char('"')).utf16()),
                nullptr, SW_SHOWNORMAL));
            hr = r > 32 ? S_OK : E_FAIL;
        }
        if (FAILED(hr)) {
            if (error)
                *error = QObject::tr("%1 could not open %2").arg(app.name, QDir::toNativeSeparators(p));
            return false;
        }
    }
    return true;
#elif defined(__APPLE__)
    return startDetached(QStringLiteral("open"), QStringList{QStringLiteral("-a"), app.id} + paths, error);
#else
    DesktopApp d;
    if (!readDesktopFile(app.id, QFileInfo(app.id).fileName(), &d)) {
        if (error)
            *error = QObject::tr("%1 cannot be started").arg(app.name);
        return false;
    }
    return launchDesktopApp(d, paths, error);
#endif
}

bool openWithOther(const QStringList &paths, QWidget *parent, QString *error)
{
    if (paths.isEmpty())
        return true;
#ifdef _WIN32
    for (const QString &p : paths) {
        const QString native = QDir::toNativeSeparators(p);
        OPENASINFO info = {};
        info.pcszFile = reinterpret_cast<LPCWSTR>(native.utf16());
        info.oaifInFlags = OAIF_ALLOW_REGISTRATION | OAIF_EXEC;
        const HRESULT hr = SHOpenWithDialog(parent ? reinterpret_cast<HWND>(parent->window()->winId()) : nullptr, &info);
        if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
            return true;
        if (FAILED(hr)) {
            if (error)
                *error = QObject::tr("Windows could not show its Open with dialog for %1").arg(native);
            return false;
        }
    }
    return true;
#else
    ChooseAppDialog dlg(paths, parent);
    if (dlg.exec() != QDialog::Accepted)
        return true;
    return dlg.launch(error);
#endif
}

} // namespace us
