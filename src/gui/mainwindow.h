// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "core/indexmanager.h"
#include "core/searchcontroller.h"

#include <QMainWindow>

class QAction;
class QLabel;
class QLineEdit;
class QTableView;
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

    void openRow(int row);
    void showInFolder(int row);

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
    void onFinished(quint64 id, us::SearchResultPtr result, const QString &error);
    void contextMenu(const QPoint &pos);
    void openSettings();
    void restartAsAdmin();
    void applyPrivacy(const us::PrivacyConfig &oldP, us::PrivacyConfig p, bool changePassword);
    void updateLockAction();
    void lockIndex();
    void showSyntax();
    void showAbout();
    QList<int> selectedRows() const;
    void copyText(const QStringList &lines);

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
    bool m_contentView = false; // showing a content check: live updates must not replace it
    quint64 m_lastSubmitted = 0;
    quint64 m_lastFinished = 0;
    QString m_submittedQuery;
    QString m_shownQuery;
};
