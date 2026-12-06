#include "GitPanel.h"

#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QHideEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QShowEvent>
#include <QScrollBar>
#include <QSplitter>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace nebula {
namespace {

constexpr int kMaxWatchedDirs = 128;
constexpr int kMaxWatchedFiles = 64;

bool skipGitWatchDir(const QString &name)
{
    return name == QStringLiteral(".git") || name == QStringLiteral("build")
        || name == QStringLiteral("node_modules") || name == QStringLiteral("__pycache__");
}

void syncWatcherList(QFileSystemWatcher *watcher, const QStringList &current, const QSet<QString> &wanted)
{
    QStringList remove;
    for (const QString &path : current) {
        if (!wanted.contains(path))
            remove.append(path);
    }
    if (!remove.isEmpty())
        watcher->removePaths(remove);

    QStringList add;
    for (const QString &path : wanted) {
        if (!current.contains(path))
            add.append(path);
    }
    if (!add.isEmpty())
        watcher->addPaths(add);
}

} // namespace

GitPanel::GitPanel(QWidget *parent)
    : QWidget(parent), repository_(new GitRepository(this)),
      status_(new QLabel(tr("Open a folder to use Git."), this)), error_(new QLabel(this)),
      files_(new QTreeWidget(this)), diff_(new QPlainTextEdit(this)), message_(new QLineEdit(this)),
      refresh_(new QPushButton(tr("Refresh"), this)), stage_(new QPushButton(tr("Stage"), this)),
      unstage_(new QPushButton(tr("Unstage"), this)),
      stagedDiff_(new QPushButton(tr("Staged Diff"), this)),
      unstagedDiff_(new QPushButton(tr("Unstaged Diff"), this)),
      commit_(new QPushButton(tr("Commit"), this)),
      statusRefreshTimer_(new QTimer(this)),
      watcher_(new QFileSystemWatcher(this)),
      refreshTimer_(new QTimer(this))
{
    refreshTimer_->setSingleShot(true);
    refreshTimer_->setInterval(120);
    statusRefreshTimer_->setInterval(1500);
    connect(statusRefreshTimer_, &QTimer::timeout, this, [this] {
        if (isVisible() && !repository_->root().isEmpty() && !repository_->busy())
            repository_->refresh();
    });
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    error_->setTextFormat(Qt::PlainText);
    error_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    error_->setWordWrap(true);
    error_->hide();
    files_->setHeaderLabels({tr("Index"), tr("Work Tree"), tr("Path")});
    files_->setRootIsDecorated(false);
    files_->setUniformRowHeights(true);
    files_->resizeColumnToContents(0);
    files_->resizeColumnToContents(1);
    diff_->setReadOnly(true);
    diff_->setLineWrapMode(QPlainTextEdit::NoWrap);
    diff_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    diff_->setPlaceholderText(tr("Select a file and choose a diff."));
    message_->setPlaceholderText(tr("Commit message"));
    message_->setAccessibleName(tr("Commit message"));

    auto *tools = new QGridLayout;
    tools->addWidget(stage_, 0, 0);
    tools->addWidget(unstage_, 0, 1);
    tools->addWidget(stagedDiff_, 1, 0);
    tools->addWidget(unstagedDiff_, 1, 1);

    auto *splitter = new QSplitter(Qt::Vertical, this);
    splitter->addWidget(files_);
    splitter->addWidget(diff_);
    splitter->setStretchFactor(1, 1);

    auto *commitRow = new QHBoxLayout;
    commitRow->addWidget(message_, 1);
    commitRow->addWidget(commit_);

    auto *layout = new QVBoxLayout(this);
    auto *summary = new QHBoxLayout;
    summary->addWidget(status_, 1);
    summary->addWidget(refresh_);
    layout->addLayout(summary);
    layout->addWidget(error_);
    layout->addLayout(tools);
    layout->addWidget(splitter, 1);
    layout->addLayout(commitRow);

    connect(repository_, &GitRepository::messageChanged, this, [this](const QString &message) {
        if (diffPath_.isEmpty())
            status_->setText(message);
    });
    connect(repository_, &GitRepository::errorOccurred, this, [this](const QString &error) {
        error_->setText(error);
        error_->show();
    });
    connect(repository_, &GitRepository::statusReady, this, &GitPanel::updateStatus);
    connect(repository_, &GitRepository::busyChanged, this, &GitPanel::updateControls);
    connect(repository_, &GitRepository::commitSucceeded, message_, &QLineEdit::clear);
    connect(repository_, &GitRepository::diffReady, this, [this](const QString &title, const QString &diff) {
        status_->setText(title);
        const auto text = diff.isEmpty() ? tr("No changes in this diff.") : diff;
        if (diff_->toPlainText() != text) {
            auto *scroll = diff_->verticalScrollBar();
            const int position = scroll->value();
            diff_->setPlainText(text);
            scroll->setValue(position);
        }
    });
    connect(files_, &QTreeWidget::itemSelectionChanged, this, &GitPanel::updateControls);
    connect(message_, &QLineEdit::textChanged, this, &GitPanel::updateControls);
    connect(message_, &QLineEdit::returnPressed, commit_, &QPushButton::click);
    connect(refresh_, &QPushButton::clicked, this, [this] {
        error_->hide();
        repository_->refresh();
    });
    connect(stage_, &QPushButton::clicked, this, [this] {
        if (const auto *entry = selectedEntry()) {
            error_->hide();
            repository_->stage(*entry);
        }
    });
    connect(unstage_, &QPushButton::clicked, this, [this] {
        if (const auto *entry = selectedEntry()) {
            error_->hide();
            repository_->unstage(*entry);
        }
    });
    connect(stagedDiff_, &QPushButton::clicked, this, [this] {
        if (const auto *entry = selectedEntry()) {
            error_->hide();
            if (diffPath_ != entry->path || diffStaged_ != true)
                diff_->clear();
            diffPath_ = entry->path;
            diffStaged_ = true;
            repository_->showDiff(*entry, diffStaged_);
        }
    });
    connect(unstagedDiff_, &QPushButton::clicked, this, [this] {
        if (const auto *entry = selectedEntry()) {
            error_->hide();
            if (diffPath_ != entry->path || diffStaged_ != false)
                diff_->clear();
            diffPath_ = entry->path;
            diffStaged_ = false;
            repository_->showDiff(*entry, diffStaged_);
        }
    });
    connect(files_, &QTreeWidget::itemActivated, this, [this] {
        if (unstagedDiff_->isEnabled())
            unstagedDiff_->click();
        else if (stagedDiff_->isEnabled())
            stagedDiff_->click();
    });
    connect(commit_, &QPushButton::clicked, this, [this] {
        error_->hide();
        repository_->commit(message_->text());
    });
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, [this] { scheduleRefresh(); });
    connect(watcher_, &QFileSystemWatcher::fileChanged, this, [this](const QString &path) {
        if (QFileInfo::exists(path) && !watcher_->files().contains(path))
            watcher_->addPath(path);
        scheduleRefresh();
    });
    connect(refreshTimer_, &QTimer::timeout, this, [this] {
        if (!isVisible() || repository_->workspace().isEmpty())
            return;
        if (repository_->busy()) {
            pendingRefresh_ = true;
            return;
        }
        error_->hide();
        repository_->refresh();
    });
    updateControls();
}

void GitPanel::setWorkspace(const QString &root)
{
    if (root.isEmpty())
        statusRefreshTimer_->stop();
    else
        statusRefreshTimer_->start();
    if (root == repository_->workspace()) {
        if (!root.isEmpty() && !repository_->busy()) {
            error_->hide();
            repository_->refresh();
        }
        syncWatchers();
        return;
    }
    diffPath_.clear();
    diff_->clear();
    message_->clear();
    error_->hide();
    pendingRefresh_ = false;
    refreshTimer_->stop();
    repository_->setWorkspace(root);
    syncWatchers();
}

void GitPanel::scheduleRefresh()
{
    if (!isVisible() || repository_->workspace().isEmpty())
        return;
    refreshTimer_->start();
}

void GitPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    syncWatchers();
    if (!repository_->workspace().isEmpty() && !repository_->busy())
        scheduleRefresh();
}

void GitPanel::hideEvent(QHideEvent *event)
{
    refreshTimer_->stop();
    pendingRefresh_ = false;
    QWidget::hideEvent(event);
    syncWatchers();
}

const GitEntry *GitPanel::selectedEntry() const
{
    const auto *current = files_->currentItem();
    if (!current || !current->isSelected())
        return nullptr;
    const auto index = current->data(0, Qt::UserRole).toInt();
    return index >= 0 && index < entries_.size() ? &entries_.at(index) : nullptr;
}

void GitPanel::updateStatus(const QList<GitEntry> &entries)
{
    if (entries != entries_ || files_->topLevelItemCount() != 2) {
        const auto *current = selectedEntry();
        const QString selected = current ? current->path : QString{};
        files_->clear();
        entries_ = entries;
        int stagedCount = 0;
        int unstagedCount = 0;
        for (const auto &entry : entries_) {
            stagedCount += entry.staged();
            unstagedCount += entry.unstaged();
        }
        auto *stagedGroup = new QTreeWidgetItem(files_,
            {tr("Staged Changes (%1)").arg(stagedCount), QString{}, QString{}});
        stagedGroup->setData(0, Qt::UserRole, -1);
        stagedGroup->setFlags(Qt::ItemIsEnabled);
        stagedGroup->setFirstColumnSpanned(true);
        stagedGroup->setExpanded(true);
        auto *unstagedGroup = new QTreeWidgetItem(files_,
            {tr("Changes (%1)").arg(unstagedCount), QString{}, QString{}});
        unstagedGroup->setData(0, Qt::UserRole, -1);
        unstagedGroup->setFlags(Qt::ItemIsEnabled);
        unstagedGroup->setFirstColumnSpanned(true);
        unstagedGroup->setExpanded(true);
        for (qsizetype index = 0; index < entries_.size(); ++index) {
            const auto &entry = entries_.at(index);
            const QString path = entry.originalPath.isEmpty() ? entry.path
                : tr("%1 → %2").arg(entry.originalPath, entry.path);
            auto addEntry = [&](QTreeWidgetItem *group) {
                auto *item = new QTreeWidgetItem(group, {QString(entry.index), QString(entry.workTree), path});
                item->setData(0, Qt::UserRole, index);
                item->setToolTip(2, path);
                if (entry.path == selected)
                    files_->setCurrentItem(item);
            };
            if (entry.staged()) addEntry(stagedGroup);
            if (entry.unstaged()) addEntry(unstagedGroup);
        }
    }
    if (!diffPath_.isEmpty()) {
        const auto displayed = std::find_if(entries_.cbegin(), entries_.cend(), [this](const GitEntry &entry) {
            return entry.path == diffPath_ && (diffStaged_ ? entry.staged() : entry.unstaged());
        });
        if (displayed != entries_.cend()) {
            repository_->showDiff(*displayed, diffStaged_);
            return;
        }
        diffPath_.clear();
        diff_->clear();
    }
    if (!repository_->root().isEmpty()) {
        status_->setText(entries_.isEmpty() ? tr("Working tree clean.")
            : tr("%n changed file(s)", nullptr, entries_.size()));
    }
    updateControls();
    syncWatchers();
}

void GitPanel::updateControls()
{
    const bool available = !repository_->busy();
    if (available && pendingRefresh_ && isVisible() && !repository_->workspace().isEmpty()) {
        pendingRefresh_ = false;
        repository_->refresh();
        return;
    }
    const auto *entry = selectedEntry();
    refresh_->setEnabled(available);
    stage_->setEnabled(available && entry && entry->unstaged());
    unstage_->setEnabled(available && entry && entry->staged());
    stagedDiff_->setEnabled(unstage_->isEnabled());
    unstagedDiff_->setEnabled(stage_->isEnabled());
    const bool hasStaged = std::any_of(entries_.cbegin(), entries_.cend(),
                                       [](const GitEntry &item) { return item.staged(); });
    const bool hasMessage = !message_->text().trimmed().isEmpty();
    commit_->setEnabled(available && hasStaged && hasMessage);
    commit_->setToolTip(!available ? tr("Git is busy.")
        : !hasStaged ? tr("Stage at least one change before committing.")
        : !hasMessage ? tr("Enter a commit message.") : tr("Commit staged changes."));
}

void GitPanel::syncWatchers()
{
    if (!isVisible() || repository_->workspace().isEmpty()) {
        syncWatcherList(watcher_, watcher_->directories(), {});
        syncWatcherList(watcher_, watcher_->files(), {});
        return;
    }

    const QString base = repository_->root().isEmpty() ? repository_->workspace() : repository_->root();
    QSet<QString> wantedDirs;
    QStringList queue{base};
    while (!queue.isEmpty() && wantedDirs.size() < kMaxWatchedDirs) {
        const QString dirPath = queue.takeFirst();
        if (!QFileInfo(dirPath).isDir())
            continue;
        wantedDirs.insert(dirPath);
        const QDir dir(dirPath);
        for (const QFileInfo &entry : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name)) {
            if (entry.isSymLink() || skipGitWatchDir(entry.fileName()))
                continue;
            queue.append(entry.filePath());
        }
    }

    QSet<QString> wantedFiles;
    const QDir baseDir(base);
    for (const QString &gitDir : {QStringLiteral(".git"), QStringLiteral(".git/refs/heads")}) {
        const QString path = baseDir.filePath(gitDir);
        if (QFileInfo(path).isDir() && wantedDirs.size() < kMaxWatchedDirs)
            wantedDirs.insert(path);
    }
    for (const QString &gitFile : {QStringLiteral(".git/index"), QStringLiteral(".git/HEAD")}) {
        const QString path = baseDir.filePath(gitFile);
        if (QFileInfo::exists(path))
            wantedFiles.insert(path);
    }
    for (const GitEntry &entry : entries_) {
        if (wantedFiles.size() >= kMaxWatchedFiles)
            break;
        const QString path = baseDir.filePath(entry.path);
        if (QFileInfo(path).isFile())
            wantedFiles.insert(path);
    }

    syncWatcherList(watcher_, watcher_->directories(), wantedDirs);
    syncWatcherList(watcher_, watcher_->files(), wantedFiles);
}

}
