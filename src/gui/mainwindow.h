// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "core/indexmanager.h"
#include "core/searchcontroller.h"
#include "core/updater.h"

#include <functional>

#include <QMainWindow>

class QAction;
class QComboBox;
class QLabel;
class QPushButton;
class QMenu;
class QLineEdit;
class QTableView;
class QToolButton;
class ResultModel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(us::IndexManager *manager, QWidget *parent = nullptr);
    ~MainWindow() override;

    // For tests.
    QLineEdit *searchEdit() const { return m_edit; }
    ResultModel *model() const { return m_model; }
    quint64 lastFinishedId() const { return m_lastFinished; }

    // For tests: pinned paths, and the content check without its dialogs.
    QStringList pins() const { return m_pins; }
    void setPinsForTest(const QStringList &p);
    bool runContentCheck(bool showDialogs);
    us::Updater *updater() const { return m_updater; }
    // For tests: the locations searches are limited to (empty = all).
    QStringList locations() const { return m_locations; }
    void setLocations(const QStringList &roots);
    QToolButton *locationButton() const { return m_locButton; }

    void openRow(int row);
    void showInFolder(int row);

    // Deletes the selected results: to the Bin, or for good. Asks first (each time).
    void deleteSelected(bool permanent);
    // For tests: answers the confirmation instead of the dialog (true = go ahead).
    void setConfirmDeleteForTest(std::function<bool(const QString &question)> answer)
    {
        m_confirmForTest = std::move(answer);
    }

    // Renames the current result (F2), asking for the new name.
    void renameSelected();
    // For tests: gives the new name instead of the dialog (empty = cancel). Problems are
    // reported to answer again with the reason, instead of a message box.
    void setRenameForTest(std::function<QString(const QString &current, const QString &problem)> answer)
    {
        m_renameForTest = std::move(answer);
    }

    // View menu (as in FSearch). For tests: the widgets and the column actions.
    QComboBox *filterBox() const { return m_filterBox; }
    QPushButton *searchButton() const { return m_searchButton; }
    QTableView *resultView() const { return m_view; }
    QAction *columnAction(int column) const;
    QAction *statusBarAction() const { return m_showStatusBar; }
    QAction *filterAction() const { return m_showFilter; }
    QAction *searchButtonAction() const { return m_showSearchButton; }
    // The result filter id (us::resultFilters()), e.g. "all" or "audio".
    QString resultFilter() const;
    void setResultFilter(const QString &id);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
    void closeEvent(QCloseEvent *e) override;
    void showEvent(QShowEvent *e) override;

private:
    void search();
    void onIndexChanged();
    void togglePins(const QList<int> &rows);
    void setQueryWord(const QString &word);
    void checkDuplicatesByContent();
    void checkForUpdates(bool userAsked);
    void onUpdateChecked(bool ok, bool available, const us::ReleaseInfo &info, const QString &message);
    void showUpdateDialog(const us::ReleaseInfo &info);
    void setUpdateAvailable(bool on);
    void downloadAndInstallNow(const us::ReleaseInfo &info);
    // The Path column (or Name, when Path is hidden) takes the width that is left, so the
    // list has no empty space on the right at any window size.
    void updateStretchColumn();
    void showColumnMenu(const QPoint &globalPos);
    bool installAndQuit(bool relaunch);
    void onFinished(quint64 id, us::SearchResultPtr result, const QString &error);
    void contextMenu(const QPoint &pos);
    void openSettings();
    void restartAsAdmin();
    void applyPrivacy(const us::PrivacyConfig &oldP, us::PrivacyConfig p, bool changePassword);
    void updateLockAction();
    void lockIndex();
    void showSyntax();
    void showAbout();
    void rebuildLocationMenu();
    QString memoryNowText() const;
    QList<int> selectedRows() const;
    QStringList pathsOf(const QList<int> &rows) const;
    void copyText(const QStringList &lines);
    void deletePaths(QStringList paths, bool permanent);
    void renamePathAsk(const QString &path);
    void addOpenWithMenu(QMenu *menu, const QStringList &paths);
    // A result that arrives while the user is selecting (mouse held down in the list)
    // or has the context menu open waits until they are done.
    void holdResults(bool hold);

    us::IndexManager *m_manager;
    us::SearchController *m_search;
    ResultModel *m_model;
    QLineEdit *m_edit;
    QTableView *m_view;
    QLabel *m_countLabel;
    QLabel *m_indexLabel;
    QAction *m_case;
    QAction *m_path;
    QAction *m_regex;
    QAction *m_lockAction = nullptr;
    QStringList m_pins;
    QStringList m_locations;      // index roots searches are limited to (empty = all)
    QToolButton *m_locButton = nullptr;
    QMenu *m_locMenu = nullptr;
    QComboBox *m_filterBox = nullptr;
    QPushButton *m_searchButton = nullptr;
    QMenu *m_columnMenu = nullptr;
    QAction *m_showStatusBar = nullptr;
    QAction *m_showFilter = nullptr;
    QAction *m_showSearchButton = nullptr;
    us::Updater *m_updater = nullptr;
    QToolButton *m_updateButton = nullptr;
    QAction *m_updateAction = nullptr; // Help menu: the same as m_updateButton
    us::ReleaseInfo m_available;
    bool m_userCheck = false;
    bool m_installOnClose = false; // automatic mode: a checked update installs when USearch closes
    bool m_contentView = false; // showing a content check: live updates must not replace it
    quint64 m_lastSubmitted = 0;
    quint64 m_lastFinished = 0;
    QString m_submittedQuery;
    QString m_shownQuery;
    QString m_submittedFilter; // the query without the sort order
    QString m_shownFilter;
    int m_holdResults = 0;
    struct Pending {
        quint64 id = 0;
        us::SearchResultPtr result;
        QString error;
    } m_pending;
    std::function<bool(const QString &)> m_confirmForTest;
    std::function<QString(const QString &, const QString &)> m_renameForTest;
    // Selected when the next result shows it (after a rename).
    QString m_selectAfter;
};
