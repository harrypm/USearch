// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#include "mainwindow.h"

#include "core/duplicates.h"
#include "core/fileops.h"
#include "openwith.h"
#include "core/platform.h"
#include "elevate.h"
#include "resultmodel.h"
#include "securitydialogs.h"
#include "settingsdialog.h"
#include "theme.h"
#include "updatedialog.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QSignalBlocker>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QItemSelection>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QDialog>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QEventLoop>
#include <QProcess>
#include <QPushButton>
#include <QProgressDialog>
#include <QRegularExpression>
#include <QScreen>
#include <QStyle>
#include <QScrollBar>
#include <QSettings>
#include <QStatusBar>
#include <QTableView>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <set>
#include <thread>
#include <unordered_set>

using namespace us;

MainWindow::MainWindow(IndexManager *manager, QWidget *parent)
    : QMainWindow(parent)
    , m_manager(manager)
{
    setWindowTitle(tr("USearch"));
    m_search = new SearchController(manager, this);
    m_model = new ResultModel(this);

    auto *central = new QWidget(this);
    auto *v = new QVBoxLayout(central);
    v->setContentsMargins(4, 4, 4, 0);
    v->setSpacing(4);
    m_edit = new QLineEdit(central);
    m_edit->setPlaceholderText(tr("Search  (e.g.  *.mkv size:>1gb   or   report ext:pdf dm:thisyear)"));
    m_edit->setClearButtonEnabled(true);
    m_edit->installEventFilter(this);
    // Search in: all locations, or only some drives / indexed folders (results only).
    m_locMenu = new QMenu(tr("Search &in"), this);
    m_locButton = new QToolButton(central);
    m_locButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    // No setMenu(): that draws a drop-down arrow in the corner. The menu opens
    // under the button on click instead.
    connect(m_locButton, &QToolButton::clicked, this, [this] {
        m_locMenu->popup(m_locButton->mapToGlobal(QPoint(0, m_locButton->height())));
    });
    m_locButton->setToolTip(tr("Search all indexed locations, or only the drives and folders you tick. "
                               "Indexing is not affected."));
    // Drives come and go: the list is made again each time it opens.
    connect(m_locMenu, &QMenu::aboutToShow, this, &MainWindow::rebuildLocationMenu);
    // View > Show Search Button: runs the search again (results are live, so this is
    // only needed after the files changed on a drive that is not watched).
    m_searchButton = new QPushButton(tr("Search"), central);
    m_searchButton->setToolTip(tr("Search again"));
    m_searchButton->setAutoDefault(false);
    connect(m_searchButton, &QPushButton::clicked, this, &MainWindow::search);
    // View > Show Filter: only folders, files, audio, pictures... (FSearch's filters).
    m_filterBox = new QComboBox(central);
    m_filterBox->setToolTip(tr("Show only this kind of result"));
    for (const ResultFilter &f : resultFilters())
        m_filterBox->addItem(QCoreApplication::translate("ResultFilter", f.name.toUtf8().constData()), f.id);
    m_filterBox->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(4);
    searchRow->addWidget(m_edit, 1);
    searchRow->addWidget(m_searchButton);
    searchRow->addWidget(m_filterBox);
    searchRow->addWidget(m_locButton);
    v->addLayout(searchRow);

    m_view = new QTableView(central);
    m_view->setModel(m_model);
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setShowGrid(false);
    m_view->setAlternatingRowColors(true);
    m_view->setWordWrap(false);
    m_view->setSortingEnabled(true);
    m_view->setDragEnabled(true);
    m_view->setDragDropMode(QAbstractItemView::DragOnly);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->verticalHeader()->hide();
    m_view->verticalHeader()->setDefaultSectionSize(fontMetrics().height() + 6);
    QHeaderView *header = m_view->horizontalHeader();
    header->setSortIndicator(ResultModel::NameCol, Qt::AscendingOrder);
    header->setStretchLastSection(false);
    header->setSectionResizeMode(QHeaderView::Interactive);
    header->setMinimumSectionSize(40);
    m_view->setColumnWidth(ResultModel::NameCol, 300);
    m_view->setColumnWidth(ResultModel::PathCol, 420);
    m_view->setColumnWidth(ResultModel::TypeCol, 150);
    m_view->setColumnWidth(ResultModel::ExtCol, 80);
    m_view->setColumnWidth(ResultModel::SizeCol, 100);
    m_view->setColumnWidth(ResultModel::ModifiedCol, 150);
    // As FSearch: Type is off until turned on (View > Columns, or right-click the header).
    header->setSectionHidden(ResultModel::TypeCol, true);
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header, &QHeaderView::customContextMenuRequested, this,
            [this, header](const QPoint &pos) { showColumnMenu(header->mapToGlobal(pos)); });
    m_view->installEventFilter(this);
    m_view->viewport()->installEventFilter(this); // mouse release: apply a held result
    v->addWidget(m_view, 1);
    setCentralWidget(central);

    m_countLabel = new QLabel(this);
    m_indexLabel = new QLabel(this);
    statusBar()->addWidget(m_countLabel, 1);
#ifdef _WIN32
    if (!us::isElevated() && m_manager->config().useNtfsMft) {
        // Like WizTree: whole NTFS drives are read in seconds, but only as administrator.
        auto *fast = new QToolButton(this);
        fast->setText(tr("⚡ Fast NTFS indexing: restart as administrator"));
        fast->setAutoRaise(true);
        connect(fast, &QToolButton::clicked, this, &MainWindow::restartAsAdmin);
        statusBar()->addPermanentWidget(fast);
    }
#endif
    m_updater = new Updater(this);
    m_updateButton = new QToolButton(this);
    m_updateButton->setAutoRaise(true);
    m_updateButton->setVisible(false);
    statusBar()->addPermanentWidget(m_updateButton);
    connect(m_updateButton, &QToolButton::clicked, this, [this] {
        if (m_updater->isReady())
            installAndQuit(true);
        else
            showUpdateDialog(m_available);
    });
    connect(m_updater, &Updater::checkFinished, this, &MainWindow::onUpdateChecked);
    statusBar()->addPermanentWidget(m_indexLabel);

    // Menus
    QMenu *file = menuBar()->addMenu(tr("&File"));
    QAction *rescan = file->addAction(tr("&Rescan index"), m_manager, &IndexManager::rescan);
    rescan->setShortcut(QKeySequence(Qt::Key_F5));
    QAction *settings = file->addAction(tr("&Settings…"), this, &MainWindow::openSettings);
    settings->setShortcut(QKeySequence::Preferences);
    file->addSeparator();
    QAction *ren = file->addAction(tr("Re&name…"), this, &MainWindow::renameSelected);
    ren->setShortcut(QKeySequence(Qt::Key_F2));
    ren->setShortcutContext(Qt::WidgetShortcut);
    m_view->addAction(ren);
    // Delete / Shift+Delete only while the results have the focus (not in the search box).
    QAction *bin = file->addAction(tr("Move to &Bin"), this, [this] { deleteSelected(false); });
    bin->setShortcut(QKeySequence(Qt::Key_Delete));
    bin->setShortcutContext(Qt::WidgetShortcut);
    m_view->addAction(bin);
    QAction *del = file->addAction(tr("&Delete permanently…"), this, [this] { deleteSelected(true); });
    del->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Delete));
    del->setShortcutContext(Qt::WidgetShortcut);
    m_view->addAction(del);
#ifdef _WIN32
    file->addSeparator();
    if (!us::isElevated())
        file->addAction(tr("Restart as &administrator (fast NTFS indexing)"), this, &MainWindow::restartAsAdmin);
    QAction *always = file->addAction(tr("Always run as a&dministrator"));
    always->setCheckable(true);
    always->setChecked(alwaysRunAsAdmin());
    connect(always, &QAction::toggled, this, [](bool on) { setAlwaysRunAsAdmin(on); });
#endif
    file->addSeparator();
    m_lockAction = file->addAction(tr("&Lock index"), this, &MainWindow::lockIndex);
    m_lockAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));
    updateLockAction();
    file->addSeparator();
    QAction *quit = file->addAction(tr("&Quit"), this, &QWidget::close);
    quit->setShortcut(QKeySequence::Quit);

    QMenu *sm = menuBar()->addMenu(tr("&Search"));
    sm->addMenu(m_locMenu);
    sm->addSeparator();
    m_case = sm->addAction(tr("Match &case"));
    m_case->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    m_path = sm->addAction(tr("Match &path"));
    m_path->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_U));
    m_regex = sm->addAction(tr("&Regex"));
    m_regex->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    QSettings s;
    for (QAction *a : {m_case, m_path, m_regex}) {
        a->setCheckable(true);
        connect(a, &QAction::toggled, this, &MainWindow::search);
    }
    m_case->setChecked(s.value(QStringLiteral("search/case"), false).toBool());
    m_path->setChecked(s.value(QStringLiteral("search/path"), false).toBool());
    m_regex->setChecked(s.value(QStringLiteral("search/regex"), false).toBool());
    sm->addSeparator();
    QAction *focus = sm->addAction(tr("Focus search box"), this, [this] {
        m_edit->setFocus();
        m_edit->selectAll();
    });
    focus->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_L), QKeySequence(Qt::CTRL | Qt::Key_F)});
    sm->addSeparator();
    QAction *pin = sm->addAction(tr("&Pin / unpin selected"), this, [this] { togglePins(selectedRows()); });
    pin->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
    sm->addAction(tr("Show pinned &only"), this, [this] { setQueryWord(QStringLiteral("pinned:")); });
    sm->addAction(tr("U&npin all…"), this, [this] {
        if (m_pins.isEmpty())
            return;
        if (QMessageBox::question(this, tr("Unpin all"), tr("Unpin all %n item(s)?", nullptr, int(m_pins.size())))
            != QMessageBox::Yes)
            return;
        setPinsForTest({});
    });
    QMenu *dupes = sm->addMenu(tr("Find &duplicates"));
    dupes->addAction(tr("Same name and size"), this, [this] { setQueryWord(QStringLiteral("dupe:")); });
    dupes->addAction(tr("Same name"), this, [this] { setQueryWord(QStringLiteral("dupe:name")); });
    dupes->addAction(tr("Same size"), this, [this] { setQueryWord(QStringLiteral("dupe:size")); });
    dupes->addSeparator();
    dupes->addAction(tr("Check duplicates by &content…"), this, &MainWindow::checkDuplicatesByContent);

    QMenu *view = menuBar()->addMenu(tr("&View"));
    QMenu *themeMenu = view->addMenu(tr("&Theme"));
    auto *themes = new QActionGroup(this);
    const struct {
        Theme t;
        const char *label;
    } choices[] = {{Theme::Dark, QT_TR_NOOP("&Dark")}, {Theme::Light, QT_TR_NOOP("&Light")},
                   {Theme::System, QT_TR_NOOP("&System")}};
    for (const auto &c : choices) {
        QAction *a = themeMenu->addAction(tr(c.label));
        a->setCheckable(true);
        a->setChecked(currentTheme() == c.t);
        a->setData(int(c.t));
        themes->addAction(a);
        connect(a, &QAction::triggered, this, [t = c.t] {
            applyTheme(t);
            saveTheme(t);
        });
    }

    view->addSeparator();
    m_showStatusBar = view->addAction(tr("Show Status &Bar"));
    m_showFilter = view->addAction(tr("Show &Filter"));
    m_showSearchButton = view->addAction(tr("Show Search B&utton"));
    for (QAction *a : {m_showStatusBar, m_showFilter, m_showSearchButton})
        a->setCheckable(true);
    connect(m_showStatusBar, &QAction::toggled, statusBar(), &QWidget::setVisible);
    connect(m_showFilter, &QAction::toggled, this, [this](bool on) {
        m_filterBox->setVisible(on);
        if (!on && resultFilter() != QLatin1String("all"))
            setResultFilter(QStringLiteral("all")); // a hidden filter must not hide results
    });
    connect(m_showSearchButton, &QAction::toggled, m_searchButton, &QWidget::setVisible);
    m_columnMenu = view->addMenu(tr("&Columns"));
    for (int c = ResultModel::PathCol; c < ResultModel::ColumnCount; ++c) {
        // Name is always shown.
        QAction *a = m_columnMenu->addAction(m_model->headerData(c, Qt::Horizontal, Qt::DisplayRole).toString());
        a->setCheckable(true);
        a->setData(c);
        connect(a, &QAction::toggled, this, [this, c](bool on) {
            m_view->horizontalHeader()->setSectionHidden(c, !on);
            updateStretchColumn();
        });
    }
    connect(m_filterBox, &QComboBox::currentIndexChanged, this, &MainWindow::search);

    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("Search &syntax"), this, &MainWindow::showSyntax)->setShortcut(QKeySequence::HelpContents);
    help->addAction(tr("Check for &updates…"), this, [this] { checkForUpdates(true); });
    m_updateAction = help->addAction(QString(), m_updateButton, &QToolButton::click);
    m_updateAction->setVisible(false);
    help->addAction(tr("&About USearch"), this, &MainWindow::showAbout);

    connect(m_edit, &QLineEdit::textChanged, this, &MainWindow::search);
    connect(m_search, &SearchController::finished, this, &MainWindow::onFinished);
    connect(m_model, &ResultModel::sortRequested, this, &MainWindow::search);
    connect(m_manager, &IndexManager::indexChanged, this, &MainWindow::onIndexChanged);
    connect(m_manager, &IndexManager::statusChanged, m_indexLabel, &QLabel::setText);
    connect(m_view, &QTableView::doubleClicked, this, [this](const QModelIndex &i) { openRow(i.row()); });
    connect(m_view, &QTableView::customContextMenuRequested, this, &MainWindow::contextMenu);

    restoreGeometry(s.value(QStringLiteral("window/geometry")).toByteArray());
    // header2: the Type and Extension columns were added (1.0.3); an older state has fewer
    // columns, so it is not restored (window/header is dropped when the window closes).
    header->restoreState(s.value(QStringLiteral("window/header2")).toByteArray());
    const int sortCol = header->sortIndicatorSection();
    m_model->setSort(ResultModel::sortKeyForColumn(sortCol >= 0 && sortCol < ResultModel::ColumnCount ? sortCol : 0),
                     header->sortIndicatorOrder() == Qt::DescendingOrder);
    header->setSectionHidden(ResultModel::NameCol, false);
    for (QAction *a : m_columnMenu->actions()) {
        const QSignalBlocker block(a);
        a->setChecked(!header->isSectionHidden(a->data().toInt()));
    }
    updateStretchColumn();
    m_showStatusBar->setChecked(s.value(QStringLiteral("view/statusBar"), true).toBool());
    m_showFilter->setChecked(s.value(QStringLiteral("view/filter"), true).toBool());
    m_showSearchButton->setChecked(s.value(QStringLiteral("view/searchButton"), false).toBool());
    statusBar()->setVisible(m_showStatusBar->isChecked());
    m_filterBox->setVisible(m_showFilter->isChecked());
    m_searchButton->setVisible(m_showSearchButton->isChecked());
    if (m_showFilter->isChecked()) {
        const QSignalBlocker block(m_filterBox); // search() runs once, at the end
        const int i = m_filterBox->findData(s.value(QStringLiteral("search/filter"), QStringLiteral("all")));
        m_filterBox->setCurrentIndex(i >= 0 ? i : 0);
    }
    if (!s.contains(QStringLiteral("window/geometry"))) {
        // First start: in the middle of the main (primary) monitor.
        QSize size(1100, 700);
        if (const QScreen *screen = QGuiApplication::primaryScreen()) {
            const QRect avail = screen->availableGeometry();
            size = size.boundedTo(avail.size());
            setGeometry(QStyle::alignedRect(Qt::LeftToRight, Qt::AlignCenter, size, avail));
        } else {
            resize(size);
        }
    }

    m_pins = loadPins();
    m_search->setPins(m_pins);
    m_locations = loadSearchLocations();
    rebuildLocationMenu(); // drops saved locations that are no longer indexed
    m_search->setLocations(m_locations);
    // Daily update check, a little after start so it never slows the first search.
    QTimer::singleShot(5000, this, [this] {
        if (UpdateSettings::load().checkDaily && m_updater->checkDue())
            checkForUpdates(false);
    });
    m_indexLabel->setText(m_manager->statusText());
    search();
}

MainWindow::~MainWindow() = default;

void MainWindow::showEvent(QShowEvent *e)
{
    QMainWindow::showEvent(e);
    applyTitleBar(this);
}

void MainWindow::restartAsAdmin()
{
    QStringList args = QCoreApplication::arguments().mid(1);
    if (!relaunchElevated(args))
        return; // UAC was declined: keep running as we are
    m_manager->saveNow();
    close();
    QCoreApplication::quit();
}

void MainWindow::checkForUpdates(bool userAsked)
{
    if (m_updater->isBusy())
        return;
    m_userCheck = userAsked;
    if (userAsked)
        statusBar()->showMessage(tr("Checking for updates…"), 5000);
    m_updater->check(userAsked);
}

void MainWindow::onUpdateChecked(bool ok, bool available, const ReleaseInfo &info, const QString &message)
{
    const bool userAsked = m_userCheck;
    m_userCheck = false;
    if (!available) {
        if (userAsked) {
            if (ok)
                QMessageBox::information(this, tr("Check for updates"), message);
            else
                QMessageBox::warning(this, tr("Check for updates"), message);
        }
        return;
    }
    m_available = info;
    m_updateButton->setText(tr("⬆ USearch %1 is available").arg(info.version));
    m_updateButton->setToolTip(tr("Click to see what is new and install it"));
    setUpdateAvailable(true);
    if (UpdateSettings::load().autoInstall && m_updater->package().canInstall() && !userAsked) {
        // Always install automatically: download in the background, install when USearch closes.
        connect(m_updater, &Updater::downloadFinished, this, [this](bool done, const QString &msg) {
            disconnect(m_updater, &Updater::downloadFinished, this, nullptr);
            if (!done) {
                statusBar()->showMessage(msg, 15000);
                return;
            }
            m_installOnClose = true;
            m_updateButton->setText(tr("⬆ USearch %1 is ready: restart to update").arg(m_available.version));
            m_updateButton->setToolTip(tr("It installs when USearch closes; click to restart now"));
            setUpdateAvailable(true);
        });
        m_updater->download(info);
        return;
    }
    if (userAsked)
        showUpdateDialog(info);
}

void MainWindow::showUpdateDialog(const ReleaseInfo &info)
{
    const PackageKind pkg = m_updater->package();
    UpdateDialog d(info, QStringLiteral("USearch"), currentVersion(), pkg.describe(), pkg.canInstall(), this);
    d.exec();
    switch (d.choice()) {
    case UpdateDialog::Install:
        downloadAndInstallNow(info);
        break;
    case UpdateDialog::OpenPage:
        QDesktopServices::openUrl(info.page);
        break;
    case UpdateDialog::Skip:
        m_updater->setSkippedVersion(info.version);
        setUpdateAvailable(false);
        break;
    case UpdateDialog::Later:
        break;
    }
}

QString MainWindow::resultFilter() const
{
    const QString id = m_filterBox->currentData().toString();
    return id.isEmpty() ? QStringLiteral("all") : id;
}

void MainWindow::setResultFilter(const QString &id)
{
    const int i = m_filterBox->findData(id);
    m_filterBox->setCurrentIndex(i >= 0 ? i : 0); // runs the search when it changes
}

QAction *MainWindow::columnAction(int column) const
{
    for (QAction *a : m_columnMenu->actions()) {
        if (a->data().toInt() == column)
            return a;
    }
    return nullptr;
}

void MainWindow::showColumnMenu(const QPoint &globalPos)
{
    holdResults(true);
    m_columnMenu->exec(globalPos);
    holdResults(false);
}

void MainWindow::updateStretchColumn()
{
    QHeaderView *h = m_view->horizontalHeader();
    const int stretch = h->isSectionHidden(ResultModel::PathCol) ? ResultModel::NameCol : ResultModel::PathCol;
    for (int c = 0; c < ResultModel::ColumnCount; ++c) {
        if (c == stretch) {
            h->setSectionResizeMode(c, QHeaderView::Stretch);
            continue;
        }
        if (h->sectionResizeMode(c) == QHeaderView::Stretch) {
            // Leaving stretch mode keeps the stretched width; give it a sensible one.
            h->setSectionResizeMode(c, QHeaderView::Interactive);
            h->resizeSection(c, c == ResultModel::NameCol ? 300 : 420);
        }
    }
}

void MainWindow::setUpdateAvailable(bool on)
{
    m_updateButton->setVisible(on);
    // The status bar can be hidden (View > Show Status Bar): the Help menu always has it.
    m_updateAction->setVisible(on);
    if (on)
        m_updateAction->setText(m_updateButton->text());
}

void MainWindow::downloadAndInstallNow(const ReleaseInfo &info)
{
    if (m_updater->isReady() && m_updater->readyRelease().version == info.version) {
        installAndQuit(true); // already downloaded and checked in the background
        return;
    }
    if (m_updater->isBusy() && !m_updater->isDownloading())
        m_updater->cancel(); // a check is running: it would never send downloadFinished
    QProgressDialog dlg(tr("Downloading USearch %1…").arg(info.version), tr("Cancel"), 0, 1000, this);
    dlg.setWindowTitle(tr("Update"));
    dlg.setWindowModality(Qt::WindowModal);
    dlg.setMinimumDuration(0);
    dlg.setAutoClose(false);
    dlg.setAutoReset(false);
    QEventLoop loop;
    bool ok = false;
    QString message;
    auto c1 = connect(m_updater, &Updater::downloadProgress, &dlg, [&](qint64 got, qint64 total) {
        if (total <= 0)
            total = info.assetSize;
        dlg.setValue(total > 0 ? int(std::min<qint64>(999, got * 1000 / total)) : 0);
        dlg.setLabelText(tr("Downloading USearch %1…\n%2 of %3")
                             .arg(info.version, formatSize(got), formatSize(total > 0 ? total : got)));
    });
    auto c2 = connect(m_updater, &Updater::downloadFinished, &loop, [&](bool done, const QString &msg) {
        ok = done;
        message = msg;
        loop.quit();
    });
    connect(&dlg, &QProgressDialog::canceled, &loop, [&] {
        m_updater->cancel();
        message = tr("Cancelled.");
        loop.quit();
    });
    m_updater->download(info);
    if (m_updater->isBusy())
        loop.exec();
    disconnect(c1);
    disconnect(c2);
    dlg.close();
    if (!ok) {
        QMessageBox::warning(this, tr("Update"), message);
        return;
    }
    installAndQuit(true);
}

bool MainWindow::installAndQuit(bool relaunch)
{
    QString err;
    if (!m_updater->launchInstall(QCoreApplication::applicationPid(), relaunch, &err)) {
        QMessageBox::warning(this, tr("Update"), err);
        return false;
    }
    m_installOnClose = false; // the helper is already waiting
    close();
    return true;
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    if (m_installOnClose && m_updater->isReady()) {
        QString err;
        m_installOnClose = false;
        if (!m_updater->launchInstall(QCoreApplication::applicationPid(), false, &err))
            qWarning("update not installed: %s", qPrintable(err));
    }
    QSettings s;
    s.setValue(QStringLiteral("window/geometry"), saveGeometry());
    s.setValue(QStringLiteral("window/header2"), m_view->horizontalHeader()->saveState());
    s.remove(QStringLiteral("window/header")); // the state from before the Type / Extension columns
    s.setValue(QStringLiteral("view/statusBar"), m_showStatusBar->isChecked());
    s.setValue(QStringLiteral("view/filter"), m_showFilter->isChecked());
    s.setValue(QStringLiteral("view/searchButton"), m_showSearchButton->isChecked());
    s.setValue(QStringLiteral("search/filter"), resultFilter());
    s.setValue(QStringLiteral("search/case"), m_case->isChecked());
    s.setValue(QStringLiteral("search/path"), m_path->isChecked());
    s.setValue(QStringLiteral("search/regex"), m_regex->isChecked());
    e->accept();
}

void MainWindow::onIndexChanged()
{
    if (m_contentView)
        return; // keep the content check on screen until the search changes
    search();
}

void MainWindow::setPinsForTest(const QStringList &p)
{
    m_pins = p;
    savePins(m_pins);
    m_search->setPins(m_pins);
    search();
}

void MainWindow::togglePins(const QList<int> &rows)
{
    QStringList paths;
    for (int r : rows) {
        const QString p = m_model->fullPath(r);
        if (!p.isEmpty())
            paths << p;
    }
    if (paths.isEmpty())
        return;
    bool allPinned = true;
    for (const QString &p : paths)
        allPinned = allPinned && m_pins.contains(p);
    QStringList pins = m_pins;
    for (const QString &p : paths) {
        if (allPinned)
            pins.removeAll(p);
        else if (!pins.contains(p))
            pins << p;
    }
    setPinsForTest(pins);
}

void MainWindow::setQueryWord(const QString &word)
{
    // One dupe:/pinned: word at a time; the rest of the search stays.
    QString t = m_edit->text();
    t.remove(QRegularExpression(QStringLiteral("(^|\\s)(dupes?:\\S*|pin(ned)?:)(?=\\s|$)"),
                                QRegularExpression::CaseInsensitiveOption));
    t = t.trimmed();
    m_edit->setText(t.isEmpty() ? word : t + QLatin1Char(' ') + word);
    m_edit->setFocus();
}

void MainWindow::checkDuplicatesByContent()
{
    runContentCheck(true);
}

bool MainWindow::runContentCheck(bool showDialogs)
{
    SearchResultPtr r = m_model->result();
    if (!r || !r->index || r->group.empty()) {
        if (showDialogs)
            QMessageBox::information(this, tr("Check duplicates by content"),
                                     tr("First list possible duplicates with Search → Find duplicates "
                                        "(or type dupe: in the search box), then check them by content."));
        return false;
    }
    std::vector<std::vector<uint32_t>> cand(r->groups);
    for (size_t i = 0; i < r->ids.size(); ++i)
        cand[r->group[i]].push_back(r->ids[i]);
    const IndexPtr ix = r->index;
    auto progress = std::make_shared<ContentCheckProgress>();
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    auto done = std::make_shared<std::atomic<bool>>(false);
    auto out = std::make_shared<ContentCheckResult>();
    std::thread worker([=] {
        *out = groupByContent(*ix, cand, progress.get(), cancel.get());
        *done = true;
    });
    {
        QProgressDialog dlg(tr("Comparing file contents…"), tr("Cancel"), 0, 1000, this);
        dlg.setWindowTitle(tr("Check duplicates by content"));
        dlg.setWindowModality(Qt::WindowModal);
        dlg.setMinimumDuration(400);
        dlg.setAutoClose(false);
        dlg.setAutoReset(false);
        QEventLoop loop;
        QTimer tick;
        connect(&tick, &QTimer::timeout, &loop, [&] {
            if (*done) {
                loop.quit();
                return;
            }
            if (!showDialogs)
                return;
            const uint64_t total = progress->bytesTotal.load();
            const uint64_t got = progress->bytesDone.load();
            dlg.setValue(total ? int(std::min<uint64_t>(999, got * 1000 / total)) : 0);
            dlg.setLabelText(tr("Comparing file contents…\n%1 of %2 files · %3 read")
                                 .arg(progress->filesDone.load())
                                 .arg(progress->filesTotal.load())
                                 .arg(formatSize(int64_t(got))));
        });
        connect(&dlg, &QProgressDialog::canceled, &loop, [&] { *cancel = true; });
        tick.start(100);
        loop.exec();
        tick.stop();
    }
    worker.join();
    if (out->cancelled) {
        m_countLabel->setText(tr("Content check cancelled"));
        return false;
    }
    auto res = std::make_shared<SearchResult>();
    res->index = ix;
    for (size_t g = 0; g < out->groups.size(); ++g) {
        const auto &grp = out->groups[g];
        for (uint32_t id : grp) {
            res->ids.push_back(id);
            res->group.push_back(uint32_t(g));
            ++res->files;
        }
        res->extraCopyBytes += ix->entries[grp[0]].size * int64_t(grp.size() - 1);
    }
    res->groups = out->groups.size();
    m_lastSubmitted = ~quint64(0); // a search still running must not replace this view
    m_shownQuery.clear();
    m_model->setResult(res);
    m_contentView = true;
    const QLocale loc;
    QString text = tr("Content check: %1 identical files in %2 sets  ·  %3 in extra copies  ·  %4 read")
                       .arg(loc.toString(qulonglong(res->files)), loc.toString(qulonglong(res->groups)),
                            formatSize(res->extraCopyBytes), formatSize(int64_t(out->bytesRead)));
    if (!out->unreadable.empty())
        text += tr("  ·  %1 could not be read").arg(out->unreadable.size());
    m_countLabel->setText(text);
    QStringList bad;
    for (size_t i = 0; i < out->unreadable.size() && i < 20; ++i)
        bad << QString::fromStdString(out->unreadable[i]);
    m_countLabel->setToolTip(bad.isEmpty() ? QString() : tr("Could not be read:\n%1").arg(bad.join(QLatin1Char('\n'))));
    return true;
}

void MainWindow::search()
{
    m_contentView = false;
    m_countLabel->setToolTip(QString());
    SearchOptions o;
    o.matchCase = m_case->isChecked();
    o.matchPath = m_path->isChecked();
    o.regex = m_regex->isChecked();
    o.filter = resultFilterQuery(resultFilter());
    m_submittedFilter = m_edit->text() + QChar(0x1f) + QString::number(o.matchCase) + QString::number(o.matchPath)
        + QString::number(o.regex) + QChar(0x1f) + resultFilter();
    m_submittedQuery = m_submittedFilter + QChar(0x1f) + QString::number(int(m_model->sortKey()))
        + QString::number(int(m_model->sortDescending()));
    m_lastSubmitted = m_search->submit(m_edit->text(), o, m_model->sortKey(), m_model->sortDescending());
}

void MainWindow::onFinished(quint64 id, SearchResultPtr result, const QString &error)
{
    if (id != m_lastSubmitted)
        return; // an older search; a newer one is on its way
    if (m_holdResults > 0 || ((QApplication::mouseButtons() & Qt::LeftButton) && m_view->viewport()->underMouse())) {
        m_pending = {id, result, error}; // applied when the user lets go (holdResults)
        return;
    }
    m_pending = {};
    const int scroll = m_view->verticalScrollBar()->value();
    const SearchResultPtr old = m_model->result();
    // Same query on a new snapshot (files changed), or sorted another way: the same
    // files stay selected, by entry (rows move when files come and go).
    const bool keepSelection = old && old->index && m_shownFilter == m_submittedFilter;
    const bool keepScroll = old && m_shownQuery == m_submittedQuery;
    std::vector<uint32_t> selIds;
    uint32_t curId = kNoParent;
    bool allSelected = false;
    if (keepSelection) {
        const QModelIndexList sel = m_view->selectionModel()->selectedRows();
        allSelected = !sel.isEmpty() && sel.size() == m_model->rowCount();
        if (!allSelected) {
            selIds.reserve(size_t(sel.size()));
            for (const QModelIndex &i : sel) {
                if (i.row() < int(old->ids.size()))
                    selIds.push_back(old->ids[size_t(i.row())]);
            }
        }
        const int cur = m_view->currentIndex().row();
        if (cur >= 0 && cur < int(old->ids.size()))
            curId = old->ids[size_t(cur)];
    }
    m_shownQuery = m_submittedQuery;
    m_shownFilter = m_submittedFilter;
    m_model->setResult(result);
    m_lastFinished = id;
    if (keepSelection && result->index) {
        const Index &oi = *old->index;
        const Index &ni = *result->index;
        const bool sameIndex = old->index == result->index;
        // Ids stay the same through live updates; after a save (compacted) or a rescan
        // they do not, and the path finds the entry again.
        auto mapIds = [&](std::vector<uint32_t> ids) {
            std::vector<uint32_t> out;
            std::vector<std::string> lost;
            constexpr size_t kMaxByPath = 50000;
            for (uint32_t i : ids) {
                if (sameIndex) {
                    out.push_back(i);
                } else if (i < ni.size() && !ni.isDeleted(i) && ni.name(i) == oi.name(i)
                           && (ids.size() > kMaxByPath || ni.path(i) == oi.path(i))) {
                    out.push_back(i);
                } else if (ids.size() <= kMaxByPath && i < oi.size()) {
                    lost.push_back(oi.path(i));
                }
            }
            for (uint32_t i : resolvePaths(ni, lost))
                out.push_back(i);
            return std::unordered_set<uint32_t>(out.begin(), out.end());
        };
        if (allSelected) {
            m_view->selectAll();
        } else if (!selIds.empty()) {
            const std::unordered_set<uint32_t> want = mapIds(std::move(selIds));
            QItemSelection selection;
            const int cols = m_model->columnCount() - 1;
            int start = -1;
            const int n = int(result->ids.size());
            for (int r = 0; r <= n; ++r) {
                const bool in = r < n && want.count(result->ids[size_t(r)]);
                if (in && start < 0)
                    start = r;
                if (!in && start >= 0) {
                    selection.select(m_model->index(start, 0), m_model->index(r - 1, cols));
                    start = -1;
                }
            }
            m_view->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
        }
        if (curId != kNoParent) {
            const std::unordered_set<uint32_t> cur = mapIds({curId});
            for (size_t r = 0; r < result->ids.size() && !cur.empty(); ++r) {
                if (cur.count(result->ids[r])) {
                    // Only the focus moves: the selection made above stays.
                    m_view->selectionModel()->setCurrentIndex(m_model->index(int(r), 0), QItemSelectionModel::NoUpdate);
                    if (!keepScroll)
                        m_view->scrollTo(m_model->index(int(r), 0));
                    break;
                }
            }
        }
    }
    if (keepScroll)
        m_view->verticalScrollBar()->setValue(scroll);
    if (!m_selectAfter.isEmpty() && result->index) {
        // The renamed item is a new entry: find it by its new path and select it.
        const std::vector<uint32_t> ids = resolvePaths(*result->index, {normalizePath(m_selectAfter)});
        if (!ids.empty()) {
            for (size_t r = 0; r < result->ids.size(); ++r) {
                if (result->ids[r] == ids.front()) {
                    const QModelIndex i = m_model->index(int(r), 0);
                    m_view->selectionModel()->setCurrentIndex(
                        i, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
                    m_view->scrollTo(i);
                    break;
                }
            }
            m_selectAfter.clear();
        }
    }
    const QLocale loc;
    if (!result->index) {
        // Nothing indexed yet (first scan, or locked): say so rather than "0 objects".
        m_countLabel->setText(m_manager->state() == IndexManager::State::Locked
                                  ? tr("Locked")
                                  : tr("Indexing… each drive becomes searchable as soon as it is scanned"));
        return;
    }
    if (result->groups > 0 || !result->group.empty()) {
        QString text = tr("%1 duplicates in %2 sets").arg(loc.toString(qulonglong(result->ids.size())),
                                                          loc.toString(qulonglong(result->groups)));
        if (result->extraCopyBytes > 0)
            text += tr("  ·  %1 in extra copies").arg(formatSize(result->extraCopyBytes));
        text += tr("  ·  %1 ms  ·  Search → Find duplicates → Check by content to confirm")
                    .arg(loc.toString(result->ms, 'f', 1));
        if (!error.isEmpty())
            text += QStringLiteral("  ·  ") + error;
        m_countLabel->setText(text);
        return;
    }
    QString text = tr("%1 objects").arg(loc.toString(qulonglong(result->ids.size())));
    if (!m_locations.isEmpty())
        text += tr(" in %1").arg(m_locations.join(QStringLiteral(", ")));
    if (result->pinned)
        text += tr("  ·  %1 pinned").arg(loc.toString(qulonglong(result->pinned)));
    if (!result->ids.empty())
        text += tr("  (%1 files, %2 folders)").arg(loc.toString(qulonglong(result->files)),
                                                    loc.toString(qulonglong(result->folders)));
    text += tr("  ·  %1 ms").arg(loc.toString(result->ms, 'f', 1));
    if (result->index->partial)
        text += tr("  ·  still indexing: drives not scanned yet are missing");
    if (!error.isEmpty())
        text += QStringLiteral("  ·  ") + error;
    m_countLabel->setText(text);
}

QStringList MainWindow::pathsOf(const QList<int> &rows) const
{
    QStringList out;
    for (int r : rows)
        out << m_model->fullPath(r);
    return out;
}

void MainWindow::holdResults(bool hold)
{
    m_holdResults += hold ? 1 : -1;
    if (m_holdResults == 0 && m_pending.result) {
        const Pending p = m_pending;
        m_pending = {};
        onFinished(p.id, p.result, p.error);
    }
}

void MainWindow::deleteSelected(bool permanent)
{
    deletePaths(pathsOf(selectedRows()), permanent);
}

void MainWindow::renameSelected()
{
    int row = m_view->currentIndex().isValid() ? m_view->currentIndex().row() : -1;
    if (row < 0) {
        const QList<int> rows = selectedRows();
        if (rows.isEmpty())
            return;
        row = rows.first();
    }
    renamePathAsk(m_model->fullPath(row));
}

void MainWindow::renamePathAsk(const QString &path)
{
    if (path.isEmpty())
        return;
    QStringList roots;
    for (const std::string &r : m_manager->config().nativeRoots())
        roots << QString::fromStdString(r);
    const QString refusal = renameRefusal(path, roots);
    if (!refusal.isEmpty()) {
        if (m_renameForTest)
            m_renameForTest(QString(), refusal);
        else
            QMessageBox::warning(this, tr("Not renamed"), tr("USearch does not rename this:") + QStringLiteral("\n\n") + refusal);
        return;
    }
    holdResults(true);
    struct Release {
        MainWindow *w;
        ~Release() { w->holdResults(false); }
    } release{this};
    const QFileInfo fi(path);
    const QString oldName = fi.fileName();
    QString name = oldName, problem;
    for (;;) {
        if (m_renameForTest) {
            name = m_renameForTest(name, problem);
        } else {
            QDialog dlg(this);
            dlg.setWindowTitle(tr("Rename"));
            auto *lay = new QVBoxLayout(&dlg);
            auto *where = new QLabel(QDir::toNativeSeparators(fi.absolutePath()), &dlg);
            where->setTextInteractionFlags(Qt::TextSelectableByMouse);
            lay->addWidget(where);
            auto *edit = new QLineEdit(name, &dlg);
            edit->setMinimumWidth(qMax(360, edit->fontMetrics().horizontalAdvance(name) + 40));
            lay->addWidget(edit);
            if (!problem.isEmpty()) {
                auto *err = new QLabel(problem, &dlg);
                err->setStyleSheet(QStringLiteral("color: #d9534f;"));
                err->setWordWrap(true);
                lay->addWidget(err);
            }
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
            buttons->button(QDialogButtonBox::Ok)->setText(tr("&Rename"));
            lay->addWidget(buttons);
            connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
            // Like a file manager: a file's name is selected without its extension.
            const int dot = name.lastIndexOf(QLatin1Char('.'));
            edit->setFocus();
            if (!fi.isDir() && dot > 0)
                edit->setSelection(0, dot);
            else
                edit->selectAll();
            if (dlg.exec() != QDialog::Accepted)
                return;
            name = edit->text();
        }
        if (name.isEmpty() && m_renameForTest)
            return; // the test cancelled
        if (name == oldName)
            return;
        QString newPath, err;
        if (renamePath(path, name, &newPath, &err)) {
            // Pins follow the item (and everything inside a renamed folder).
            const QString oldAbs = fi.absoluteFilePath();
            bool pinsChanged = false;
            for (QString &pin : m_pins) {
                if (pin == oldAbs) {
                    pin = newPath;
                    pinsChanged = true;
                } else if (pin.startsWith(oldAbs + QLatin1Char('/'))) {
                    pin = newPath + pin.mid(oldAbs.size());
                    pinsChanged = true;
                }
            }
            if (pinsChanged) {
                savePins(m_pins);
                m_search->setPins(m_pins);
            }
            m_selectAfter = newPath;
            // Show the change now rather than when the watcher reports it.
            m_manager->requestRefresh({{normalizePath(fi.absolutePath()), false}});
            return;
        }
        problem = tr("Could not rename: %1").arg(err);
    }
}

void MainWindow::addOpenWithMenu(QMenu *menu, const QStringList &paths)
{
    if (paths.isEmpty())
        return;
    const QString first = paths.first();
#ifdef _WIN32
    // Windows has no "Open with" for folders.
    if (QFileInfo(first).isDir())
        return;
#endif
    QMenu *sub = menu->addMenu(tr("Open &with"));
    const QList<OpenWithApp> apps = openWithApps(first);
    for (const OpenWithApp &app : apps) {
        const QString label = app.isDefault ? tr("%1 (default)").arg(app.name) : app.name;
        sub->addAction(app.icon, label, this, [this, app, paths] {
            QString err;
            if (!openWithApp(app, paths, &err))
                QMessageBox::warning(this, tr("Open with"), err);
        });
    }
    if (!apps.isEmpty())
        sub->addSeparator();
    sub->addAction(tr("&Choose another app…"), this, [this, paths] {
        QString err;
        if (!openWithOther(paths, this, &err))
            QMessageBox::warning(this, tr("Open with"), err);
    });
}

void MainWindow::deletePaths(QStringList paths, bool permanent)
{
    paths.removeDuplicates();
    paths.removeAll(QString());
    if (paths.isEmpty())
        return;
    // A folder takes everything in it along: what is inside a chosen folder is not
    // asked about (or deleted) twice.
    std::sort(paths.begin(), paths.end());
    QStringList chosen;
    for (const QString &p : paths) {
        bool inside = false;
        for (const QString &c : chosen)
            inside = inside || us::isInsidePath(normalizePath(p), normalizePath(c));
        if (!inside)
            chosen << p;
    }
    QStringList roots;
    for (const std::string &r : m_manager->config().nativeRoots())
        roots << QString::fromStdString(r);
    QStringList refused, go;
    for (const QString &p : chosen) {
        const QString why = deleteRefusal(p, roots);
        if (why.isEmpty())
            go << p;
        else
            refused << why;
    }
    if (!refused.isEmpty()) {
        QMessageBox::warning(this, tr("Not deleted"),
                             tr("USearch does not delete these:") + QStringLiteral("\n\n") + refused.join(QLatin1Char('\n')));
    }
    if (go.isEmpty())
        return;

    int folders = 0;
    for (const QString &p : go)
        folders += QFileInfo(p).isDir() && !QFileInfo(p).isSymLink() ? 1 : 0;
    const QString what = go.size() == 1 ? QDir::toNativeSeparators(go.first())
                                        : tr("these %1 items").arg(QLocale().toString(go.size()));
    QString question = permanent ? tr("Delete %1 permanently?").arg(what) : tr("Move %1 to the Bin?").arg(what);
    QString detail;
    if (go.size() > 1) {
        const int shown = int(qMin<qsizetype>(go.size(), 12));
        for (int i = 0; i < shown; ++i)
            detail += QDir::toNativeSeparators(go.at(i)) + QLatin1Char('\n');
        if (go.size() > shown)
            detail += tr("… and %1 more").arg(go.size() - shown) + QLatin1Char('\n');
        detail += QLatin1Char('\n');
    }
    if (folders > 0)
        detail += tr("Folders go with everything in them.") + QLatin1Char(' ');
    detail += permanent ? tr("This cannot be undone.") : tr("You can restore them from the Bin.");

    bool yes;
    if (m_confirmForTest) {
        yes = m_confirmForTest(question + QLatin1Char('\n') + detail);
    } else {
        QMessageBox box(permanent ? QMessageBox::Warning : QMessageBox::Question,
                        permanent ? tr("Delete permanently") : tr("Move to Bin"), question, QMessageBox::NoButton, this);
        box.setInformativeText(detail);
        QPushButton *ok = box.addButton(permanent ? tr("&Delete permanently") : tr("&Move to Bin"),
                                        permanent ? QMessageBox::DestructiveRole : QMessageBox::AcceptRole);
        QPushButton *cancel = box.addButton(QMessageBox::Cancel);
        // Enter must never delete for good by accident.
        box.setDefaultButton(permanent ? cancel : ok);
        box.setEscapeButton(cancel);
        box.exec();
        yes = box.clickedButton() == ok;
    }
    if (!yes)
        return;

    QProgressDialog progress(permanent ? tr("Deleting…") : tr("Moving to the Bin…"), tr("Stop"), 0, int(go.size()), this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(400);
    QStringList failed;
    std::set<std::string> parents;
    int done = 0;
    for (const QString &p : go) {
        if (progress.wasCanceled())
            break;
        progress.setValue(done++);
        QString err;
        const bool ok = permanent ? deletePermanently(p, &err) : moveToBin(p, &err);
        if (!ok)
            failed << QDir::toNativeSeparators(p) + QStringLiteral(": ") + err;
        else if (m_pins.contains(p))
            m_pins.removeAll(p);
        parents.insert(normalizePath(QFileInfo(p).absolutePath()));
    }
    progress.setValue(int(go.size()));
    savePins(m_pins);
    m_search->setPins(m_pins);
    // Show the change now rather than when the watcher reports it.
    std::vector<RefreshRequest> reqs;
    for (const std::string &d : parents)
        reqs.push_back({d, false});
    m_manager->requestRefresh(std::move(reqs));
    if (!failed.isEmpty()) {
        QMessageBox::warning(this, permanent ? tr("Not deleted") : tr("Not moved to the Bin"),
                             tr("%1 of %2 could not be done:").arg(failed.size()).arg(go.size())
                                 + QStringLiteral("\n\n") + failed.mid(0, 20).join(QLatin1Char('\n')));
    }
}

QList<int> MainWindow::selectedRows() const
{
    QList<int> rows;
    for (const QModelIndex &i : m_view->selectionModel()->selectedRows())
        rows << i.row();
    std::sort(rows.begin(), rows.end());
    if (rows.isEmpty() && m_view->currentIndex().isValid())
        rows << m_view->currentIndex().row();
    return rows;
}

void MainWindow::openRow(int row)
{
    const QString p = m_model->fullPath(row);
    if (!p.isEmpty())
        QDesktopServices::openUrl(QUrl::fromLocalFile(p));
}

void MainWindow::showInFolder(int row)
{
    const QString p = m_model->fullPath(row);
    if (p.isEmpty())
        return;
#if defined(_WIN32)
    QProcess proc;
    proc.setProgram(QStringLiteral("explorer.exe"));
    proc.setNativeArguments(QStringLiteral("/select,\"%1\"").arg(QDir::toNativeSeparators(p)));
    proc.startDetached();
#elif defined(__APPLE__)
    QProcess::startDetached(QStringLiteral("open"), {QStringLiteral("-R"), p});
#else
    // Most Linux file managers implement org.freedesktop.FileManager1.
    QProcess dbus;
    dbus.start(QStringLiteral("dbus-send"),
               {QStringLiteral("--session"), QStringLiteral("--print-reply"),
                QStringLiteral("--dest=org.freedesktop.FileManager1"), QStringLiteral("--type=method_call"),
                QStringLiteral("/org/freedesktop/FileManager1"),
                QStringLiteral("org.freedesktop.FileManager1.ShowItems"),
                QStringLiteral("array:string:") + QUrl::fromLocalFile(p).toString(QUrl::FullyEncoded),
                QStringLiteral("string:")});
    if (!dbus.waitForFinished(3000) || dbus.exitStatus() != QProcess::NormalExit || dbus.exitCode() != 0)
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(p).absolutePath()));
#endif
}

void MainWindow::copyText(const QStringList &lines)
{
    QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
}

void MainWindow::contextMenu(const QPoint &pos)
{
    const QModelIndex at = m_view->indexAt(pos);
    if (!at.isValid())
        return;
    if (!m_view->selectionModel()->isRowSelected(at.row(), QModelIndex()))
        m_view->setCurrentIndex(at);
    const QList<int> rows = selectedRows();
    // Live updates wait while the menu is open: the rows stay the ones clicked on.
    holdResults(true);
    struct Release {
        MainWindow *w;
        ~Release() { w->holdResults(false); }
    } release{this};
    const QStringList paths = pathsOf(rows);
    QMenu menu(this);
    menu.addAction(tr("&Open"), this, [this, rows] {
        for (int r : rows)
            openRow(r);
    });
    addOpenWithMenu(&menu, paths);
    menu.addAction(tr("Show in &folder"), this, [this, rows] {
        if (!rows.isEmpty())
            showInFolder(rows.first());
    });
    menu.addSeparator();
    bool allPinned = true;
    for (int r : rows)
        allPinned = allPinned && m_pins.contains(m_model->fullPath(r));
    menu.addAction(allPinned ? tr("Un&pin") : tr("&Pin to top"), this, [this, rows] { togglePins(rows); })
        ->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
    if (m_model->result() && !m_model->result()->group.empty() && !m_contentView)
        menu.addAction(tr("Check duplicates by &content…"), this, &MainWindow::checkDuplicatesByContent);
    menu.addSeparator();
    menu.addAction(tr("Copy full &path"), this, [this, rows] {
        QStringList l;
        for (int r : rows)
            l << m_model->fullPath(r);
        copyText(l);
    });
    menu.addAction(tr("Copy &name"), this, [this, rows] {
        QStringList l;
        for (int r : rows)
            l << m_model->name(r);
        copyText(l);
    });
    menu.addAction(tr("Copy folder pa&th"), this, [this, rows] {
        QStringList l;
        for (int r : rows)
            l << m_model->folderPath(r);
        copyText(l);
    });
    menu.addSeparator();
    const QString current = m_model->fullPath(at.row());
    menu.addAction(tr("Re&name…"), this, [this, current] { renamePathAsk(current); })
        ->setShortcut(QKeySequence(Qt::Key_F2));
    menu.addAction(tr("Move to &Bin"), this, [this, paths] { deletePaths(paths, false); })
        ->setShortcut(QKeySequence(Qt::Key_Delete));
    menu.addAction(tr("&Delete permanently…"), this, [this, paths] { deletePaths(paths, true); })
        ->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Delete));
    // The chosen action runs before exec() returns, so results stay held through the
    // delete confirmation too; deleting acts on the paths captured above.
    menu.exec(m_view->viewport()->mapToGlobal(pos));
}

bool MainWindow::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_view->viewport() && e->type() == QEvent::MouseButtonRelease && m_pending.result) {
        // A result came while the user was selecting with the mouse: show it now.
        QTimer::singleShot(0, this, [this] {
            if (m_pending.result && m_holdResults == 0 && !(QApplication::mouseButtons() & Qt::LeftButton)) {
                const Pending p = m_pending;
                m_pending = {};
                onFinished(p.id, p.result, p.error);
            }
        });
    }
    if (e->type() == QEvent::KeyPress) {
        auto *k = static_cast<QKeyEvent *>(e);
        if (o == m_edit) {
            if (k->key() == Qt::Key_Down || k->key() == Qt::Key_PageDown) {
                m_view->setFocus();
                if (!m_view->currentIndex().isValid() && m_model->rowCount() > 0)
                    m_view->setCurrentIndex(m_model->index(0, 0));
                return true;
            }
            if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) {
                const int row = m_view->currentIndex().isValid() ? m_view->currentIndex().row() : 0;
                if (m_model->rowCount() > 0)
                    openRow(row);
                return true;
            }
        } else if (o == m_view) {
            if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) {
                if (k->modifiers() & Qt::ControlModifier) {
                    if (m_view->currentIndex().isValid())
                        showInFolder(m_view->currentIndex().row());
                } else {
                    for (int r : selectedRows())
                        openRow(r);
                }
                return true;
            }
            if (k->key() == Qt::Key_Up && m_view->currentIndex().row() <= 0) {
                m_edit->setFocus();
                return true;
            }
            if (k->matches(QKeySequence::Copy)) {
                QStringList l;
                for (int r : selectedRows())
                    l << m_model->fullPath(r);
                copyText(l);
                return true;
            }
            // Typing in the list goes to the search box.
            if (!k->text().isEmpty() && k->text().at(0).isPrint()
                && !(k->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
                m_edit->setFocus();
                m_edit->insert(k->text());
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(o, e);
}

void MainWindow::openSettings()
{
    QString status = m_manager->scanNotes();
    const QString w = m_manager->watcherText();
    if (!w.isEmpty())
        status += (status.isEmpty() ? QString() : QStringLiteral("\n")) + tr("Live updates: %1").arg(w);
    const PrivacyConfig oldPrivacy = PrivacyConfig::load();
    SettingsDialog d(m_manager->config(), oldPrivacy, status, this, m_manager->memoryLimitMiB(), memoryNowText());
    if (d.exec() != QDialog::Accepted)
        return;
    const IndexConfig old = m_manager->config();
    const IndexConfig c = d.config();
    c.save();
    d.updates().save();
    if (c.fingerprint() != old.fingerprint() || c.watch != old.watch || c.useNtfsMft != old.useNtfsMft
        || c.rescanMinutes != old.rescanMinutes)
        m_manager->setConfig(c);
    rebuildLocationMenu(); // indexed locations may have changed
    m_search->setLocations(m_locations);
    if (d.memoryLimitMiB() != m_manager->memoryLimitMiB()) {
        saveMemoryLimitMiB(d.memoryLimitMiB());
        m_manager->setMemoryLimitMiB(d.memoryLimitMiB());
    }
    applyPrivacy(oldPrivacy, d.privacy(), d.changePasswordRequested());
}

void MainWindow::applyPrivacy(const PrivacyConfig &oldP, PrivacyConfig p, bool changePassword)
{
    m_manager->setCipher(Cipher(p.cipher)); // used at the next save of an encrypted index
    if (p.forgetOnRestart) {
        m_manager->setPersistence(IndexManager::Persistence::None); // shreds the saved file
        m_manager->setMasterKey(nullptr);
        p.encrypt = false;
    } else if (p.encrypt) {
        // A new strength needs a new key, and the key comes from the password.
        const bool strengthChanged = m_manager->masterKey()
            && kdfStrengthOf(m_manager->masterKey()->kdf) != KdfStrength(p.kdfStrength);
        const bool needKey = !oldP.encrypt || oldP.forgetOnRestart || changePassword || strengthChanged
            || !m_manager->masterKey();
        if (needKey) {
            SetPasswordDialog pd(p.keyFile, KdfStrength(p.kdfStrength), this);
            if (strengthChanged && !changePassword)
                pd.setWindowTitle(tr("Re-enter the master password for the new strength"));
            if (pd.exec() != QDialog::Accepted || !pd.key()) {
                if (m_manager->masterKey())
                    p.kdfStrength = int(kdfStrengthOf(m_manager->masterKey()->kdf)); // unchanged
                p.encrypt = oldP.encrypt && !oldP.forgetOnRestart && m_manager->masterKey();
                if (!p.encrypt)
                    m_manager->setPersistence(IndexManager::Persistence::Plain);
                p.save();
                updateLockAction();
                return;
            }
            p.keyFile = pd.keyFile();
            m_manager->setMasterKey(pd.key());
        }
        m_manager->setPersistence(IndexManager::Persistence::Encrypted);
        m_manager->saveNow(); // replace the file in its encrypted form right away
    } else {
        m_manager->setMasterKey(nullptr);
        m_manager->setPersistence(IndexManager::Persistence::Plain);
        m_manager->saveNow();
    }
    p.save();
    updateLockAction();
}

void MainWindow::updateLockAction()
{
    const PrivacyConfig p = PrivacyConfig::load();
    m_lockAction->setVisible(p.encrypt && !p.forgetOnRestart);
}

void MainWindow::lockIndex()
{
    m_manager->lock();
    m_model->setResult(nullptr);
    m_countLabel->setText(tr("Locked"));
    for (;;) {
        const PrivacyConfig p = PrivacyConfig::load();
        UnlockDialog d(m_manager->databasePath(), p.keyFile, this);
        if (d.exec() != QDialog::Accepted) {
            close(); // like KeePass: closing the unlock prompt quits
            return;
        }
        PrivacyConfig np = p;
        np.keyFile = d.keyFile();
        np.save();
        m_manager->setMasterKey(d.key()); // null when skipped: nothing is saved this session
        m_manager->start(m_manager->config(), !d.skipped());
        break;
    }
    search();
}

void MainWindow::showSyntax()
{
    QMessageBox::information(this, tr("Search syntax"), tr(
        "<table cellspacing=4>"
        "<tr><td><b>foo bar</b></td><td>names containing foo and bar</td></tr>"
        "<tr><td><b>foo | bar</b>, foo OR bar</td><td>either</td></tr>"
        "<tr><td><b>!foo</b>, NOT foo</td><td>not containing foo</td></tr>"
        "<tr><td><b>( … )</b></td><td>grouping</td></tr>"
        "<tr><td><b>\"a b\"</b></td><td>text with spaces</td></tr>"
        "<tr><td><b>*.mp4</b>, img_??.jpg</td><td>wildcards (match the whole name)</td></tr>"
        "<tr><td><b>music/beatles</b></td><td>a separator searches the full path</td></tr>"
        "<tr><td><b>ext:</b>mp4;mkv</td><td>extensions</td></tr>"
        "<tr><td><b>file:</b> / <b>folder:</b></td><td>only files / only folders (file:foo works too)</td></tr>"
        "<tr><td><b>size:</b>&gt;1gb, size:10kb..2mb, size:large</td><td>size (empty tiny small medium large huge gigantic)</td></tr>"
        "<tr><td><b>dm:</b>today, dm:2024-05, dm:&gt;2024-01-01, dm:2023..2024</td><td>date modified (also yesterday, thisweek, thismonth, thisyear, lastweek, lastmonth, lastyear)</td></tr>"
        "<tr><td><b>parent:</b>C:\\Users</td><td>direct children of a folder</td></tr>"
        "<tr><td><b>case:</b> <b>path:</b> <b>regex:</b> <b>exact:</b></td><td>per-term modifiers, e.g. case:README regex:^\\d+\\.txt$</td></tr>"
        "</table><p>Keys: Enter opens, Ctrl+Enter shows in folder, Ctrl+C copies paths, F2 renames, Delete moves to the Bin, Shift+Delete deletes for good (both ask first), F5 rescans.</p>"));
}

void MainWindow::showAbout()
{
    QMessageBox::about(this, tr("About USearch"), tr(
        "<h3>USearch – Universal Search %1</h3>"
        "<p>Instant file name search for Windows, macOS and Linux.</p>"
        "<p>Made by <a href=\"https://github.com/harrypm\">Harry Munday</a></p>"
        "<p>The index is rebuilt in the background and swapped in when ready, "
        "so searching never waits for an update.</p>"
        "<p>Design based on <a href=\"https://github.com/cboxdoerfer/fsearch\">FSearch</a> "
        "by Christian Boxdörfer. Licensed under the GNU GPL v2 or later.</p>")
        .arg(QApplication::applicationVersion()));
}

void MainWindow::setLocations(const QStringList &roots)
{
    m_locations = roots;
    saveSearchLocations(m_locations);
    rebuildLocationMenu();
    m_search->setLocations(m_locations);
    search();
}

void MainWindow::rebuildLocationMenu()
{
    // Indexed locations, and the drives mounted inside them (a USB drive or a second
    // disk in /media/<user>, /run/media/<user> or /mnt, a volume under an indexed folder).
    QStringList indexed;
    const std::vector<std::string> roots = m_manager->config().nativeRoots();
    for (const std::string &r : roots)
        indexed << QString::fromStdString(r);
    auto rootOf = [&](const QString &l) -> QString {
        for (const QString &r : indexed) {
            if (sameRootPath(l.toStdString(), r.toStdString()))
                return r;
        }
        return QString();
    };
    auto insideIndexed = [&](const QString &l) {
        for (const std::string &r : roots) {
            if (isInsidePath(l.toStdString(), r))
                return true;
        }
        return false;
    };
    std::vector<MountedDrive> drives;
    for (const MountedDrive &d : mountedDrives()) {
        if (rootOf(d.path).isEmpty() && insideIndexed(d.path))
            drives.push_back(d);
    }

    // Saved choices that are no longer indexed are dropped. A drive that is not mounted
    // now stays chosen (it is searched again once it is plugged in).
    QStringList kept;
    for (const QString &l : m_locations) {
        const QString r = rootOf(l);
        if (!r.isEmpty())
            kept << r;
        else if (insideIndexed(l))
            kept << l;
    }
    if (kept != m_locations) {
        m_locations = kept;
        saveSearchLocations(m_locations);
    }

    auto addChoice = [this, &indexed](const QString &path, const QString &text) {
        QAction *a = m_locMenu->addAction(text);
        a->setCheckable(true);
        a->setChecked(m_locations.contains(path));
        a->setToolTip(tr("Tick several to search them together"));
        connect(a, &QAction::triggered, this, [this, path, indexed](bool on) {
            QStringList next = m_locations;
            if (on && !next.contains(path))
                next << path;
            if (!on)
                next.removeAll(path);
            bool everyRoot = true;
            for (const QString &r : indexed)
                everyRoot = everyRoot && next.contains(r);
            if (everyRoot)
                next.clear(); // every location ticked = all
            setLocations(next);
        });
    };
    m_locMenu->clear();
    QAction *all = m_locMenu->addAction(tr("All locations"));
    all->setCheckable(true);
    all->setChecked(m_locations.isEmpty());
    connect(all, &QAction::triggered, this, [this] { setLocations({}); });
    m_locMenu->addSeparator();
    for (const QString &r : indexed)
        addChoice(r, r);
    QStringList shown;
    if (!drives.empty())
        m_locMenu->addSection(tr("Drives"));
    for (const MountedDrive &d : drives) {
        QString text = d.name == QFileInfo(d.path).fileName() ? d.path : d.name + QStringLiteral("  ") + d.path;
        text += QStringLiteral("  (%1").arg(d.fsType);
        if (d.bytesTotal > 0)
            text += QStringLiteral(", ") + QLocale().formattedDataSize(d.bytesTotal, 1, QLocale::DataSizeSIFormat);
        text += QLatin1Char(')');
        addChoice(d.path, text);
        shown << d.path;
    }
    for (const QString &l : m_locations) {
        if (rootOf(l).isEmpty() && !shown.contains(l))
            addChoice(l, tr("%1  (not mounted)").arg(l));
    }

    auto label = [&drives](const QString &l) {
        for (const MountedDrive &d : drives) {
            if (d.path == l)
                return d.name;
        }
        return l;
    };
    if (m_locations.isEmpty())
        m_locButton->setText(tr("All locations"));
    else if (m_locations.size() == 1)
        m_locButton->setText(tr("In %1").arg(label(m_locations.first())));
    else
        m_locButton->setText(tr("In %1 locations").arg(m_locations.size()));
    m_locButton->setToolTip(m_locations.isEmpty()
                                ? tr("Searching all indexed locations. Click to search only some of them, "
                                     "or one drive.")
                                : tr("Searching only in: %1").arg(m_locations.join(QStringLiteral(", "))));
}

QString MainWindow::memoryNowText() const
{
    const IndexManager::MemoryInfo m = m_manager->memoryInfo();
    if (m.indexBytes == 0)
        return QString();
    const QString size = formatSize(int64_t(m.indexBytes));
    if (m.onDisk && m.changeBytes > 0)
        return tr("index %1, read from the index file on disk, plus %2 of recent changes in memory "
                  "until the next save")
            .arg(size, formatSize(int64_t(m.changeBytes)));
    if (m.onDisk)
        return tr("index %1, read from the index file on disk").arg(size);
    if (!m.canUseDisk)
        return tr("index %1, in memory (an encrypted or forgotten index always stays in memory)").arg(size);
    return tr("index %1, in memory").arg(size);
}
