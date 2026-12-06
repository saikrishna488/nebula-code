#pragma once

#include "GitRepository.h"

#include <QWidget>

class QFileSystemWatcher;
class QHideEvent;
class QLineEdit;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QShowEvent;
class QTimer;
class QTreeWidget;

namespace nebula {

class GitPanel : public QWidget {
    Q_OBJECT

public:
    explicit GitPanel(QWidget *parent = nullptr);
    void setWorkspace(const QString &root);
    void scheduleRefresh();

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    const GitEntry *selectedEntry() const;
    void updateStatus(const QList<GitEntry> &entries);
    void updateControls();
    void syncWatchers();

    GitRepository *repository_;
    QLabel *status_;
    QLabel *error_;
    QTreeWidget *files_;
    QPlainTextEdit *diff_;
    QLineEdit *message_;
    QPushButton *refresh_;
    QPushButton *stage_;
    QPushButton *unstage_;
    QPushButton *stagedDiff_;
    QPushButton *unstagedDiff_;
    QPushButton *commit_;
    QTimer *statusRefreshTimer_;
    QList<GitEntry> entries_;
    QFileSystemWatcher *watcher_;
    QTimer *refreshTimer_;
    bool pendingRefresh_ = false;
    QString diffPath_;
    bool diffStaged_ = false;
};

}
