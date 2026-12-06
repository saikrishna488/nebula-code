#include "Workbench.h"
#include "ActivityBar.h"
#include "AppearanceDialog.h"
#include "Sidebar.h"
#include "Theme.h"
#include "WorkspaceSearch.h"
#include "editor/EditorView.h"
#include "lsp/LspClient.h"
#include "lsp/LspPanel.h"
#include "terminal/TerminalDock.h"
#include "terminal/TerminalSession.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDir>
#include <QDockWidget>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QMouseEvent>
#include <QInputDialog>
#include <QJsonArray>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QProcess>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QUrl>

namespace nebula {
namespace {
class HoverTabBar final : public QTabBar {
public:
  explicit HoverTabBar(QWidget *parent = nullptr) : QTabBar(parent) {
    setMouseTracking(true);
    connect(this, &QTabBar::currentChanged, this,
            [this] { refreshButtons(); });
  }
protected:
  void tabInserted(int index) override {
    QTabBar::tabInserted(index);
    refreshButtons();
  }
  void mouseMoveEvent(QMouseEvent *event) override {
    hovered_ = tabAt(event->pos());
    refreshButtons();
    QTabBar::mouseMoveEvent(event);
  }
  void leaveEvent(QEvent *event) override {
    hovered_ = -1;
    refreshButtons();
    QTabBar::leaveEvent(event);
  }
private:
  void refreshButtons() {
    for (int i = 0; i < count(); ++i) {
      for (auto side : {QTabBar::LeftSide, QTabBar::RightSide}) {
        if (auto *button = tabButton(i, side)) {
          auto *effect = qobject_cast<QGraphicsOpacityEffect *>(button->graphicsEffect());
          if (!effect) {
            effect = new QGraphicsOpacityEffect(button);
            button->setGraphicsEffect(effect);
          }
          effect->setOpacity(i == hovered_ || i == currentIndex() ? 1.0 : 0.0);
        }
      }
    }
  }
  int hovered_ = -1;
};
class EditorTabs final : public QTabWidget {
public:
  EditorTabs() { setTabBar(new HoverTabBar(this)); }
};
QString languageName(const QString &path) {
  const QFileInfo file(path);
  const QString ext = file.suffix().toLower();
  if (file.fileName().compare("CMakeLists.txt", Qt::CaseInsensitive) == 0 || ext == "cmake") return "CMake";
  if (QStringList{"c", "h", "cc", "cpp", "cxx", "hpp", "hh", "hxx", "ipp", "inl", "m", "mm"}.contains(ext)) return "C / C++";
  if (ext == "py" || ext == "pyw") return "Python";
  if (ext == "json" || ext == "jsonc") return "JSON";
  if (ext == "md" || ext == "markdown") return "Markdown";
  if (QStringList{"sh", "bash", "zsh"}.contains(ext)) return "Shell";
  if (ext == "yml" || ext == "yaml") return "YAML";
  if (ext == "rs") return "Rust";
  if (ext == "html" || ext == "htm") return "HTML";
  if (ext == "xml" || ext == "svg") return "XML";
  if (ext == "css") return "CSS";
  if (ext == "diff" || ext == "patch") return "Diff";
  return QObject::tr("Plain Text");
}
EditorTheme colors(const QJsonObject &obj) {
  const auto color = [&](const char *key) {
    return QColor(obj[key].toString());
  };
  return {color("background"),
          color("foreground"),
          color("muted"),
          color("selection"),
          color("currentLine"),
          color("keyword"),
          color("string"),
          color("comment"),
          color("number"),
          color("preprocessor"),
          QFont(obj["font"].toString(), obj["pointSize"].toInt())};
}
QString titleFor(const DocumentTab *tab) {
  return tab->file.path.isEmpty() ? QObject::tr("Untitled")
                                  : QFileInfo(tab->file.path).fileName();
}
QString shellQuote(const QString &value) {
  QString escaped = value;
  escaped.replace("'", "'\\''");
  return "'" + escaped + "'";
}
} // namespace

Workbench::Workbench(const QString &root) : Workbench(root, true) {}

Workbench::Workbench(const QString &root, bool restoreWorkspace)
    : root_(root.isEmpty() ? QString() : normalizedPath(root)),
      settings_(readJson(storagePath("settings.json"))),
      commands_(
          this,
          readJson(storagePath("keybindings.json"))["bindings"].toObject()),
      rememberWorkspace_(restoreWorkspace) {
  setAttribute(Qt::WA_DeleteOnClose);
  resize(1040, 700);
  theme_ = settings_["theme"].toString("light");
  minimap_ = settings_["minimap"].toBool(false);
  tabs_ = new EditorTabs;
  tabs_->setDocumentMode(true);
  tabs_->setMovable(true);
  tabs_->setTabsClosable(true);
  auto *tabBar = tabs_->tabBar();
  tabBar->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(tabBar, &QTabBar::customContextMenuRequested, this,
          &Workbench::showTabMenu);
  connect(tabBar, &QTabBar::tabBarClicked, this, [this](int index) {
    if (index < 0)
      return;
    pinnedFocused_ = false;
    auto *tab = static_cast<DocumentTab *>(tabs_->widget(index));
    if (tab) {
      if (tab == pinnedTab_)
        tab->active = tab->primary;
      tab->active->setFocus();
    }
    updateTitle(current());
    commands_.refresh();
  });
  editorArea_ = new QSplitter;
  editorArea_->setHandleWidth(8);
  editorArea_->setChildrenCollapsible(false);
  editorArea_->addWidget(tabs_);
  setCentralWidget(editorArea_);
  const auto dock = [this](const QString &title, Qt::DockWidgetArea area,
                           QWidget *content) {
    auto *d = new QDockWidget(title, this);
    d->setObjectName(title);
    if (content)
      d->setWidget(content);
    addDockWidget(area, d);
    return d;
  };
  sidebar_ = new Sidebar(
      root_, [this](const QString &path) { openFile(path); },
      [this] { findChild<QAction *>("workspace.open")->trigger(); }, this);
  connect(sidebar_, &Sidebar::pathRenamed, this,
          [this](const QString &oldPath, const QString &newPath) {
            const QString oldNorm = normalizedPath(oldPath);
            const QString newNorm = normalizedPath(newPath);
            const QString oldPrefix = oldNorm + '/';
            for (int i = 0; i < tabs_->count(); ++i) {
              auto *tab = static_cast<DocumentTab *>(tabs_->widget(i));
              if (tab->file.path == oldNorm ||
                  tab->file.path.startsWith(oldPrefix)) {
                const QString previousPath = tab->file.path;
                const QString updatedPath =
                    tab->file.path == oldNorm
                        ? newNorm
                        : newNorm + tab->file.path.mid(oldNorm.size());
                lsp_->closeDocument(previousPath);
                tab->file.path = updatedPath;
                tab->primary->setLanguageForPath(updatedPath);
                if (tab->secondary)
                  tab->secondary->setLanguageForPath(updatedPath);
                updateLanguage(tab);
                updateTitle(tab);
              }
            }
            syncWatchedFiles();
          });
  connect(sidebar_, &Sidebar::pathDeleted, this, [this](const QString &path) {
    const QString norm = normalizedPath(path);
    const QString prefix = norm + '/';
    for (int i = tabs_->count() - 1; i >= 0; --i) {
      auto *tab = static_cast<DocumentTab *>(tabs_->widget(i));
      if (tab->file.path == norm || tab->file.path.startsWith(prefix)) {
        tab->fileMissing = true;
        updateTitle(tab);
        report(tr("File was deleted: %1").arg(tab->file.path));
      }
    }
    syncWatchedFiles();
  });
  addDockWidget(Qt::LeftDockWidgetArea, sidebar_);
  setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
  resizeDocks({sidebar_}, {200}, Qt::Horizontal);
  activity_ = new ActivityBar(this);
  addToolBar(Qt::LeftToolBarArea, activity_);
  language_ = new LspPanel;
  languageDock_ =
      dock(tr("Language Results"), Qt::BottomDockWidgetArea, language_);
  languageDock_->hide();
  terminalDock_ = new TerminalDock(this);
  addDockWidget(Qt::BottomDockWidgetArea, terminalDock_);
  terminalDock_->hide();
  terminalDock_->installEventFilter(this);
  findDock_ = dock(tr("Find and Replace"), Qt::BottomDockWidgetArea, nullptr);
  findDock_->hide();
  findInFiles_ = new FindInFilesPanel;
  findInFiles_->setRoot(root_);
  searchDock_ = dock(tr("Find in Files"), Qt::BottomDockWidgetArea, findInFiles_);
  searchDock_->hide();
  connect(findInFiles_, &FindInFilesPanel::matchActivated, this,
          [this](const QString &path, int line, int byteColumn) {
            if (!openFile(path) || !current())
              return;
            current()->active->goToLineByteColumn(line, byteColumn);
            current()->active->setFocus();
          });
  lsp_ = new LspClient(this);
  if (!settings_["clangd"].toString().isEmpty())
    lsp_->setExecutable(settings_["clangd"].toString());
  lsp_->setWorkspace(root_);
  connect(lsp_, &LspClient::errorOccurred, this, &Workbench::report);
  connect(lsp_, &LspClient::diagnosticsReady, language_,
          &LspPanel::showDiagnostics);
  connect(lsp_, &LspClient::locationsReady, this,
          [this](const QString &title, const QList<LspLocation> &items) {
            language_->showLocations(title, items);
            languageDock_->show();
            if (items.size() == 1) {
              const auto &loc = items.first();
              emit language_->locationActivated(loc.path, loc.range.start.line,
                                                loc.range.start.character);
            }
          });
  connect(language_, &LspPanel::locationActivated, this,
          [this](const QString &path, int line, int character) {
            if (!openFile(path))
              return;
            auto *view = current()->active;
            const QString text = QString::fromUtf8(view->textUtf8());
            const int offset =
                lspOffset(text, {line, character}, lsp_->positionEncoding());
            view->setCursorPosition(text.left(offset).toUtf8().size());
            view->setFocus();
          });
  connect(lsp_, &LspClient::completionReady, this,
          [this](const QString &path, int offset,
                 const QList<LspCompletion> &items) {
            auto *tab = current();
            if (!tab || tab->file.path != path || items.isEmpty())
              return;
            QPointer<EditorView> view = tab->active;
            const auto bytes = view->textUtf8();
            const QString text = QString::fromUtf8(bytes);
            if (QString::fromUtf8(bytes.left(view->cursorPosition())).size() !=
                offset)
              return;
            auto *menu = new QMenu(this);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            for (const auto &item : items.mid(0, 100)) {
              menu->addAction(item.label, this, [view, bytes, text, item] {
                if (view && view->textUtf8() == bytes)
                  view->replaceRange(
                      text.left(item.startOffset).toUtf8().size(),
                      text.left(item.endOffset).toUtf8().size(),
                      item.text.toUtf8());
              });
            }
            menu->popup(view->mapToGlobal(view->rect().center()));
          });
  documentStatus_ = new QLabel(this);
  documentStatus_->setObjectName("documentStatus");
  statusBar()->addPermanentWidget(documentStatus_);
  setupCommands();
  for (const auto *id : {"view.explorer", "view.git", "edit.find",
                         "view.terminal", "workbench.settings"})
    activity_->bind(id, findChild<QAction *>(id));
  auto refreshActivity = [this] {
    activity_->setActiveView(sidebar_->isHidden() ? QString{}
                             : sidebar_->showsSourceControl()
                                 ? "view.git"
                                 : "view.explorer");
  };
  connect(sidebar_, &QDockWidget::visibilityChanged, this, refreshActivity);
  refreshActivity();
  connect(tabs_, &QTabWidget::tabCloseRequested, this, &Workbench::closeTab);
  connect(tabs_, &QTabWidget::currentChanged, this, [this] {
    pinnedFocused_ = false;
    if (pinnedTab_ && tabs_->currentWidget() == pinnedTab_)
      pinnedTab_->active = pinnedTab_->primary;
    updateTitle(current());
    commands_.refresh();
  });
  connect(qApp, &QApplication::focusChanged, this,
          [this] { commands_.refresh(); });
  fileWatcher_ = new QFileSystemWatcher(this);
  fileChangeTimer_ = new QTimer(this);
  fileChangeTimer_->setSingleShot(true);
  // Editors and build tools often truncate and rewrite a file in several
  // steps. Wait for the burst to settle before reading the new contents.
  fileChangeTimer_->setInterval(120);
  connect(fileWatcher_, &QFileSystemWatcher::fileChanged, this,
          [this](const QString &path) {
            pendingChangedFiles_.insert(path);
            fileChangeTimer_->start();
          });
  connect(fileWatcher_, &QFileSystemWatcher::directoryChanged, this,
          [this](const QString &dir) {
            for (int i = 0; i < tabs_->count(); ++i) {
              auto *tab = static_cast<DocumentTab *>(tabs_->widget(i));
              if (tab->file.path.isEmpty())
                continue;
              if (QFileInfo(tab->file.path).absolutePath() == dir) {
                pendingChangedFiles_.insert(tab->file.path);
                fileChangeTimer_->start();
              }
            }
          });
  connect(fileChangeTimer_, &QTimer::timeout, this,
          &Workbench::processChangedFiles);
  filePollTimer_ = new QTimer(this);
  filePollTimer_->setInterval(500);
  connect(filePollTimer_, &QTimer::timeout, this,
          &Workbench::pollWatchedFiles);
  filePollTimer_->start();
  if (restoreWorkspace) {
    restoreSession(true);
    if (!tabs_->count())
      createTab({});
  }
  applyTheme();
  updateTitle(current());
  syncWatchedFiles();
  commands_.refresh();
}

Workbench *Workbench::openWorkspace(const QString &path) {
  const QString root = path.isEmpty() ? QString{} : normalizedPath(path);
  for (auto *widget : QApplication::topLevelWidgets()) {
    auto *window = dynamic_cast<Workbench *>(widget);
    if (window && window->rememberWorkspace_ && window->root_ == root &&
        window->isVisible()) {
      if (window->isMinimized())
        window->showNormal();
      window->raise();
      window->activateWindow();
      return window;
    }
  }
  auto *window = new Workbench(root);
  window->show();
  return window;
}

bool Workbench::switchWorkspace(const QString &path) {
  const QFileInfo folder(path);
  if (!path.isEmpty() && (!folder.isDir() || !folder.isReadable())) {
    report(tr("Cannot open folder %1").arg(path));
    return false;
  }
  const QString nextRoot = path.isEmpty() ? QString{} : normalizedPath(path);
  if (nextRoot == root_)
    return true;

  if (terminal_ && QMessageBox::question(
                       this, tr("Switch Folder"),
                       path.isEmpty()
                           ? tr("Close this workspace’s terminal and folder?")
                           : tr("Close this workspace’s terminal and switch to %1?")
                                 .arg(folder.fileName()),
                       QMessageBox::Yes | QMessageBox::Cancel,
                       QMessageBox::Cancel) != QMessageBox::Yes)
    return false;
  if (!canCloseTabs())
    return false;

  if (liveServer_) {
    liveServer_->kill();
    liveServer_->deleteLater();
    liveServer_ = nullptr;
    findChild<QAction *>("run.liveServer")->setText(tr("Start Live Server"));
  }

  rememberSession();
  const bool reopenTerminal = terminal_ && terminalDock_->isVisible();
  if (terminal_)
    terminalDock_->close();
  unpinSplit();
  while (tabs_->count()) {
    auto *tab = tabs_->widget(0);
    tabs_->removeTab(0);
    delete tab;
  }
  pendingChangedFiles_.clear();
  syncWatchedFiles();

  root_ = nextRoot;
  rememberWorkspace_ = true;
  lsp_->setWorkspace(root_);
  language_->clear();
  findInFiles_->setRoot(root_);
  searchDock_->hide();
  sidebar_->setWorkspace(root_);
  activity_->setActiveView(sidebar_->isHidden() ? QString{} : "view.explorer");
  if (!root_.isEmpty())
    restoreSession(false);
  if (!current())
    createTab({});
  updateTitle(current());
  syncWatchedFiles();
  applyTheme();
  commands_.refresh();
  if (reopenTerminal && !root_.isEmpty())
    toggleTerminal();
  return true;
}

Workbench::~Workbench() {
  disconnect(qApp, nullptr, this, nullptr);
  for (auto *child : findChildren<QObject *>())
    disconnect(child, nullptr, this, nullptr);
}

bool Workbench::eventFilter(QObject *object, QEvent *event) {
  if (object == terminalDock_ && event->type() == QEvent::Close && terminal_) {
    disconnect(terminal_, nullptr, this, nullptr);
    terminal_->deleteLater();
    terminal_ = nullptr;
  }
  return QMainWindow::eventFilter(object, event);
}

DocumentTab *Workbench::current() const {
  return pinnedFocused_ ? pinnedTab_
                        : static_cast<DocumentTab *>(tabs_->currentWidget());
}
void Workbench::report(const QString &message) {
  statusBar()->showMessage(message, 12000);
}

DocumentTab *Workbench::createTab(FileState file) {
  auto *tab = new DocumentTab;
  tab->setHandleWidth(8);
  tab->setChildrenCollapsible(false);
  tab->file = std::move(file);
  tab->primary = new EditorView;
  tab->primary->setLanguageForPath(tab->file.path);
  tab->primary->setTextUtf8(tab->file.bytes);
  tab->file.bytes.clear();
  tab->primary->setSavePoint();
  tab->active = tab->primary;
  tab->addWidget(tab->primary);
  tab->sync = new QTimer(tab);
  tab->sync->setSingleShot(true);
  tab->sync->setInterval(120);
  attachTab(tab);
  return tab;
}
void Workbench::attachTab(DocumentTab *tab) {
  connect(tab->sync, &QTimer::timeout, this, [this, tab] {
    lsp_->changeDocument(tab->file.path,
                         QString::fromUtf8(tab->primary->textUtf8()));
  });
  connect(tab->primary, &EditorView::textChanged, this, [this, tab] {
    if (tab->languageService) {
      lsp_->invalidateDocument(tab->file.path);
      tab->sync->start();
    }
  });
  bindView(tab, tab->primary);
  if (tab->secondary)
    bindView(tab, tab->secondary);
  tabs_->setCurrentIndex(tabs_->addTab(tab, titleFor(tab)));
  tab->active->setFocus();
  syncWatchedFiles();
  updateTitle(tab);
  updateLanguage(tab);
  syncWatchedFiles();
}
void Workbench::updateLanguage(DocumentTab *tab) {
  tab->languageService = !root_.isEmpty() &&
                         supportsClangDocument(tab->file.path) &&
                         QFileInfo(tab->file.path).size() <= 2 * 1024 * 1024;
  if (tab->languageService)
    lsp_->openDocument(tab->file.path,
                       QString::fromUtf8(tab->primary->textUtf8()));
}
void Workbench::bindView(DocumentTab *tab, EditorView *view) {
  view->setTheme(colors(currentTheme()));
  view->setMinimapVisible(minimap_);
  view->setTextWrapEnabled(settings_["textWrap"].toBool(true));
  connect(view, &EditorView::editorFocused, this, [this, tab, view] {
    pinnedFocused_ = tab == pinnedTab_ && view == tab->secondary;
    tab->active = view;
    updateTitle(tab);
    commands_.refresh();
  });
  connect(view, &EditorView::modificationChanged, this,
          [this, tab] { updateTitle(tab); });
  connect(view, &EditorView::cursorChanged, this, [this, view] {
    if (current() && current()->active == view)
      updateStatus();
  });
}
void Workbench::toggleSplit(DocumentTab *tab) {
  if (!tab)
    return;
  if (tab->secondary) {
    if (tab == pinnedTab_) {
      unpinSplit(false);
      tab = current();
    } else {
      tab->active = tab->primary;
      delete tab->secondary;
      tab->secondary = nullptr;
    }
    if (tab) {
      tab->active->setFocus();
      updateTitle(tab);
    }
    commands_.refresh();
  } else {
    splitTab(tab, false);
    updateTitle(tab);
    commands_.refresh();
  }
}
void Workbench::splitTab(DocumentTab *tab, bool left) {
  if (!tab->secondary) {
    tab->secondary = new EditorView;
    tab->secondary->shareDocumentFrom(*tab->primary);
    bindView(tab, tab->secondary);
    tab->insertWidget(left ? 0 : 1, tab->secondary);
    tab->setSizes({1, 1});
  } else {
    tab->insertWidget(left ? 0 : 1, tab->secondary);
  }
  tab->active = tab->secondary;
  tab->active->setFocus();
}
void Workbench::pinSplit(DocumentTab *tab, bool left) {
  if (!tab)
    return;
  const bool wasPinned = pinnedTab_ == tab;
  const bool sideChanged = !wasPinned || pinnedLeft_ != left;
  if (!wasPinned) {
    unpinSplit(false);
    splitTab(tab, left);
    pinnedTab_ = tab;
    pinnedPane_ = new EditorTabs;
    pinnedPane_->setDocumentMode(true);
    pinnedPane_->setTabsClosable(true);
    auto *pinnedBar = pinnedPane_->tabBar();
    pinnedBar->setStyleSheet(tabs_->tabBar()->styleSheet());
    pinnedBar->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(pinnedBar, &QTabBar::customContextMenuRequested, this,
            &Workbench::showPinnedTabMenu);
    connect(pinnedBar, &QTabBar::tabBarClicked, this, [this](int index) {
      if (index < 0 || !pinnedTab_)
        return;
      pinnedFocused_ = true;
      pinnedTab_->active = pinnedTab_->secondary;
      pinnedTab_->secondary->setFocus();
      updateTitle(pinnedTab_);
      commands_.refresh();
    });
    pinnedPane_->addTab(tab->secondary, titleFor(tab));
    connect(pinnedPane_, &QTabWidget::tabCloseRequested, this,
            [this, tab] { toggleSplit(tab); });
  }
  pinnedLeft_ = left;
  if (sideChanged) {
    editorArea_->insertWidget(left ? 0 : 1, pinnedPane_);
    editorArea_->setSizes({1, 1});
  }
  tab->secondary->show();
  tab->active = tab->secondary;
  tab->secondary->setFocus();
  pinnedFocused_ = true;
  updateTitle(tab);
  commands_.refresh();
}
void Workbench::unpinSplit(bool keepSplit) {
  if (!pinnedTab_)
    return;
  auto *tab = pinnedTab_;
  pinnedTab_ = nullptr;
  pinnedFocused_ = false;
  pinnedPane_->removeTab(0);
  pinnedPane_->hide();
  pinnedPane_->setParent(this);
  pinnedPane_->deleteLater();
  pinnedPane_ = nullptr;
  if (keepSplit) {
    tab->insertWidget(pinnedLeft_ ? 0 : 1, tab->secondary);
    tab->setSizes({1, 1});
    tab->secondary->show();
  } else {
    tab->active = tab->primary;
    delete tab->secondary;
    tab->secondary = nullptr;
  }
}
void Workbench::showTabMenu(const QPoint &position) {
  auto *bar = tabs_->tabBar();
  const int index = bar->tabAt(position);
  if (index < 0)
    return;
  auto *tab = static_cast<DocumentTab *>(tabs_->widget(index));
  QMenu menu(bar);
  menu.addAction(tr("Split Left"), this, [this, tab] { pinSplit(tab, true); });
  menu.addAction(tr("Split Right"), this, [this, tab] { pinSplit(tab, false); });
  menu.addAction(tr("Move to New Window"), this,
                 [this, tab] { moveTabToNewWindow(tab); });
  menu.addSeparator();
  menu.addAction(tr("Close Tab"), this,
                 [this, tab] { closeTab(tabs_->indexOf(tab)); });
  menu.exec(bar->mapToGlobal(position));
}
void Workbench::showPinnedTabMenu(const QPoint &position) {
  if (!pinnedPane_ || !pinnedTab_)
    return;
  auto *bar = pinnedPane_->tabBar();
  if (bar->tabAt(position) < 0)
    return;
  auto *tab = pinnedTab_;
  QMenu menu(bar);
  menu.addAction(tr("Split Left"), this, [this, tab] { pinSplit(tab, true); });
  menu.addAction(tr("Split Right"), this, [this, tab] { pinSplit(tab, false); });
  menu.addSeparator();
  menu.addAction(tr("Close Split"), this, [this, tab] { toggleSplit(tab); });
  menu.exec(bar->mapToGlobal(position));
}
void Workbench::moveTabToNewWindow(DocumentTab *tab) {
  if (tab == pinnedTab_)
    unpinSplit(true);
  auto *window = new Workbench(root_, false);
  tab->sync->stop();
  if (tab->languageService)
    lsp_->closeDocument(tab->file.path);
  disconnect(tab->sync, nullptr, this, nullptr);
  disconnect(tab->primary, nullptr, this, nullptr);
  if (tab->secondary)
    disconnect(tab->secondary, nullptr, this, nullptr);
  tabs_->removeTab(tabs_->indexOf(tab));
  if (!tabs_->count())
    createTab({});
  syncWatchedFiles();
  window->attachTab(tab);
  window->show();
  window->activateWindow();
}
bool Workbench::openFile(const QString &path) {
  const QString normalized = normalizedPath(path);
  for (int i = 0; i < tabs_->count(); ++i) {
    auto *tab = static_cast<DocumentTab *>(tabs_->widget(i));
    if (tab->file.path == normalized) {
      tabs_->setCurrentIndex(i);
      pinnedFocused_ = false;
      if (tab == pinnedTab_)
        tab->active = tab->primary;
      tab->active->setFocus();
      return true;
    }
  }
  FileState file;
  QString error;
  if (!loadFile(normalized, file, error)) {
    report(tr("Cannot open %1 — %2").arg(path, error));
    return false;
  }
  auto *empty = static_cast<DocumentTab *>(tabs_->currentWidget());
  const bool replaceBlank = empty && empty->file.path.isEmpty() &&
                            !empty->primary->isModified() && !empty->secondary;
  createTab(std::move(file));
  if (replaceBlank)
    closeTab(tabs_->indexOf(empty));
  return true;
}
void Workbench::updateStatus() {
  auto *tab = current();
  if (!documentStatus_ || !tab || !tab->active) return;
  auto *view = tab->active;
  documentStatus_->setText(tr("Line %1, Column %2    Spaces: %3    UTF-8    %4    %5")
      .arg(view->cursorLine() + 1).arg(view->cursorColumn() + 1)
      .arg(view->indentWidth()).arg(view->lineEnding()).arg(languageName(tab->file.path)));
}
void Workbench::updatePaneStyles() {
  const auto obj = currentTheme();
  const QColor panel(obj["panel"].toString());
  const auto theme = colors(obj);
  const QColor text = panel.lightnessF() > 0.52 ? QColor("#333333") : QColor("#eeeeee");
  const QColor accent = obj["dark"].toBool() ? QColor("#1683cf") : QColor("#0068b5");
  const auto style = [&](bool active) {
    return QStringLiteral("QTabBar::tab { background: %1; color: %2; padding: 8px 12px; border-right: 1px solid %3; border-top: 2px solid transparent; }"
      "QTabBar::tab:selected { background: %3; color: %4; border-top-color: %5; }"
      "QTabBar::close-button { image: url(:/nebula/icons/tab-close.png); subcontrol-position: right; }"
      "QTabBar::close-button:hover { background: %6; border-radius: 3px; }")
      .arg(panel.name(), text.name(), theme.background.name(), theme.foreground.name(), active ? accent.name() : theme.muted.name(), theme.selection.name());
  };
  tabs_->tabBar()->setStyleSheet(style(!pinnedFocused_));
  if (pinnedPane_) pinnedPane_->tabBar()->setStyleSheet(style(pinnedFocused_));
}
void Workbench::updateTitle(DocumentTab *tab) {
  if (!tab)
    return;
  updatePaneStyles();
  updateStatus();
  QString title = titleFor(tab);
  if (tab->fileMissing)
    title += tr(" (Missing)");
  if (tab->primary->isModified())
    title += " •";
  int index = tabs_->indexOf(tab);
  if (index >= 0) {
    tabs_->setTabText(index, title);
    tabs_->setTabToolTip(index, tab->file.path +
        (tab->primary->isModified() ? tr("\nUnsaved changes") : QString()));
  }
  if (tab == pinnedTab_) {
    pinnedPane_->setTabText(0, title);
    pinnedPane_->setTabToolTip(0, tab->file.path +
        (tab->primary->isModified() ? tr("\nUnsaved changes") : QString()));
  }
  if (tab == current())
    setWindowTitle(
        title + " — " +
        (root_.isEmpty() ? tr("Nebula Code") : QFileInfo(root_).fileName()));
}

bool Workbench::save(DocumentTab *tab) {
  if (!tab)
    return false;
  auto file = tab->file;
  if (file.path.isEmpty()) {
    const QString target =
        QFileDialog::getSaveFileName(this, tr("Save File"), root_);
    if (target.isEmpty())
      return false;
    file.path = normalizedPath(target);
    for (int i = 0; i < tabs_->count(); ++i) {
      if (static_cast<DocumentTab *>(tabs_->widget(i))->file.path ==
          file.path) {
        report(tr("This file is open in another tab."));
        return false;
      }
    }
  }
  const auto bytes = tab->primary->textUtf8();
  QString error;
  QByteArray expected = file.diskHash, hash;
  auto result = saveFile(file, bytes, expected, hash, error);
  if (result == SaveResult::ChangedOnDisk) {
    QFile disk(file.path);
    expected.clear();
    if (disk.exists()) {
      if (!disk.open(QIODevice::ReadOnly)) {
        report(disk.errorString());
        return false;
      }
      QCryptographicHash h(QCryptographicHash::Sha256);
      if (!h.addData(&disk)) {
        report(disk.errorString());
        return false;
      }
      expected = h.result();
    }
    if (QMessageBox::warning(
            this, tr("File changed on disk"),
            tr("Replace the current contents of %1 with your edits?")
                .arg(file.path),
            QMessageBox::Save | QMessageBox::Cancel,
            QMessageBox::Cancel) != QMessageBox::Save)
      return false;
    result = saveFile(file, bytes, expected, hash, error);
  }
  if (result != SaveResult::Saved) {
    report(error.isEmpty() ? tr("The file changed again. Edits are still open.")
                           : error);
    return false;
  }
  const bool newPath = tab->file.path != file.path;
  tab->file = file;
  tab->file.diskHash = hash;
  missingOnDiskPaths_.remove(file.path);
  externalConflictPaths_.remove(file.path);
  tab->primary->setSavePoint();
  if (newPath) {
    tab->primary->setLanguageForPath(file.path);
    if (tab->secondary)
      tab->secondary->setLanguageForPath(file.path);
    updateLanguage(tab);
  }
  tab->fileMissing = false;
  syncWatchedFiles();
  sidebar_->refreshSourceControl();
  updateTitle(tab);
  report(tr("Saved %1").arg(file.path));
  return true;
}
bool Workbench::canClose(DocumentTab *tab) {
  if (!tab->primary->isModified())
    return true;
  const auto answer = QMessageBox::question(
      this, tr("Unsaved changes"), tr("Save changes to %1?").arg(titleFor(tab)),
      QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
      QMessageBox::Save);
  return answer == QMessageBox::Discard ||
         (answer == QMessageBox::Save && save(tab));
}
void Workbench::closeTab(int index) {
  if (index < 0)
    return;
  auto *tab = static_cast<DocumentTab *>(tabs_->widget(index));
  if (!canClose(tab))
    return;
  if (tab == pinnedTab_)
    unpinSplit();
  if (tab->languageService)
    lsp_->closeDocument(tab->file.path);
  tabs_->removeTab(index);
  delete tab;
  if (!tabs_->count())
    createTab({});
  syncWatchedFiles();
}

void Workbench::setupCommands() {
  auto *file = menuBar()->addMenu(tr("File"));
  auto *edit = menuBar()->addMenu(tr("Edit"));
  auto *view = menuBar()->addMenu(tr("View"));
  auto *tools = menuBar()->addMenu(tr("Tools"));
  auto *help = menuBar()->addMenu(tr("Help"));
  auto add = [&](QMenu *menu, const QString &id, const QString &title,
                 QKeySequence keys, std::function<void()> fn,
                 std::function<bool()> enabled = {}) {
    menu->addAction(
        commands_.add(id, title, keys, std::move(fn), std::move(enabled)));
  };
  auto hasTab = [this] { return current() != nullptr; };
  add(help, "help.credits", tr("Credits"), {}, [this] {
    QMessageBox credits(QMessageBox::NoIcon, tr("Nebula Code Credits"),
                        tr("Project owner — @saikrishna488\n"
                           "Contributor — @Rakshith4529\n"
                           "Development assistance — Codex (GPT-6.2 Sol)"),
                        QMessageBox::Ok, this);
    credits.setTextFormat(Qt::PlainText);
    credits.setTextInteractionFlags(Qt::TextSelectableByMouse |
                                    Qt::TextSelectableByKeyboard);
    credits.exec();
  });
  auto editorFocus = [this] {
    auto *w = QApplication::focusWidget();
    return current() && w &&
           (current()->active == w || current()->active->isAncestorOf(w));
  };
  add(file, "file.new", tr("New File"), QKeySequence::New,
      [this] { createTab({}); });
  add(file, "file.open", tr("Open File…"), QKeySequence::Open, [this] {
    auto path = QFileDialog::getOpenFileName(this, tr("Open File"), root_);
    if (!path.isEmpty())
      openFile(path);
  });
  add(file, "workspace.open", tr("Open Folder…"), QKeySequence("Ctrl+Shift+O"),
      [this] {
        auto path =
            QFileDialog::getExistingDirectory(this, tr("Open Folder"), root_);
        if (!path.isEmpty())
          switchWorkspace(path);
      });
  add(file, "workspace.recent", tr("Open Recent Folder…"), {}, [this] {
    QStringList choices;
    for (const auto &value :
         readJson(storagePath("recent.json"))["folders"].toArray()) {
      if (QFileInfo(value.toString()).isDir())
        choices << value.toString();
    }
    if (choices.isEmpty()) {
      report(tr("No recent folders"));
      return;
    }
    auto path = QInputDialog::getItem(this, tr("Open Recent Folder"),
                                      tr("Folder"), choices, 0, false);
    if (!path.isEmpty())
      switchWorkspace(path);
  });
  add(file, "workspace.close", tr("Close Folder"), {},
      [this] { switchWorkspace({}); }, [this] { return !root_.isEmpty(); });
  add(tools, "run.file", tr("Run File"), QKeySequence("Ctrl+Alt+R"),
      [this] { runFile(); }, hasTab);
  auto hasWorkspace = [this] { return !root_.isEmpty(); };
  add(tools, "tasks.configure", tr("Configure Project Tasks…"), {},
      [this] { configureProjectTasks(); }, hasWorkspace);
  add(tools, "tasks.build", tr("Build Project"), {},
      [this] { runProjectTask("build"); }, hasWorkspace);
  add(tools, "tasks.run", tr("Run Project"), {},
      [this] { runProjectTask("run"); }, hasWorkspace);
  add(tools, "run.liveServer", tr("Start Live Server"), {},
      [this] { toggleLiveServer(); }, hasTab);
  auto *runBar = addToolBar(tr("Run"));
  runBar->setObjectName("runToolbar");
  runBar->setMovable(false);
  runBar->addAction(findChild<QAction *>("run.file"));
  runBar->addAction(findChild<QAction *>("tasks.build"));
  runBar->addAction(findChild<QAction *>("tasks.run"));
  runBar->addAction(findChild<QAction *>("run.liveServer"));
  add(
      file, "file.save", tr("Save"), QKeySequence::Save,
      [this] { save(current()); }, hasTab);
  add(
      file, "file.reload", tr("Reload from Disk"), {},
      [this] {
        auto *tab = current();
        if (tab->primary->isModified() &&
            QMessageBox::question(this, tr("Reload file"),
                                  tr("Discard edits and reload from disk?"),
                                  QMessageBox::Discard | QMessageBox::Cancel,
                                  QMessageBox::Cancel) != QMessageBox::Discard)
          return;
        FileState file;
        QString error;
        if (!loadFile(tab->file.path, file, error)) {
          report(error);
          return;
        }
        applyLoadedFile(tab, std::move(file), true);
      },
      [this] { return current() && !current()->file.path.isEmpty(); });
  add(
      file, "file.close", tr("Close Tab"), QKeySequence::Close,
      [this] {
        if (pinnedFocused_ && pinnedTab_)
          toggleSplit(pinnedTab_);
        else
          closeTab(tabs_->indexOf(current()));
      },
      hasTab);
  auto action = [&](const char *id, QString name, QKeySequence key,
                    void (EditorView::*fn)()) {
    add(
        edit, id, name, key, [this, fn] { (current()->active->*fn)(); },
        editorFocus);
  };
  action("edit.undo", tr("Undo"), QKeySequence::Undo, &EditorView::undo);
  action("edit.redo", tr("Redo"), QKeySequence::Redo, &EditorView::redo);
  action("edit.cut", tr("Cut"), QKeySequence::Cut, &EditorView::cut);
  const auto terminalFocus = [this] {
    auto *w = QApplication::focusWidget();
    return terminal_ && w && (w == terminal_ || terminal_->isAncestorOf(w));
  };
  const auto clipboardFocus = [editorFocus, terminalFocus] {
    return editorFocus() || terminalFocus();
  };
  add(
      edit, "edit.copy", tr("Copy"), QKeySequence::Copy,
      [this, terminalFocus] {
        if (terminalFocus())
          terminal_->copy();
        else
          current()->active->copy();
      },
      clipboardFocus);
  add(
      edit, "edit.paste", tr("Paste"), QKeySequence::Paste,
      [this, terminalFocus] {
        if (terminalFocus())
          terminal_->paste();
        else
          current()->active->paste();
      },
      clipboardFocus);
  action("edit.selectAll", tr("Select All"), QKeySequence::SelectAll,
         &EditorView::selectAll);
  action("edit.nextOccurrence", tr("Add Next Occurrence"),
         QKeySequence("Ctrl+D"), &EditorView::addNextOccurrence);
  action("view.zoomIn", tr("Increase Editor Font Size"),
         QKeySequence("Ctrl+="), &EditorView::zoomIn);
  action("view.zoomOut", tr("Decrease Editor Font Size"),
         QKeySequence("Ctrl+-"), &EditorView::zoomOut);
  action("view.zoomReset", tr("Reset Editor Font Size"),
         QKeySequence("Ctrl+0"), &EditorView::resetZoom);
  action("edit.fold", tr("Toggle Fold"), QKeySequence("Ctrl+Alt+["),
         &EditorView::toggleFold);
  add(
      file, "workspace.quickOpen", tr("Quick Open…"), QKeySequence("Ctrl+P"),
      [this] {
        const QString path = quickOpenFile(this, root_);
        if (!path.isEmpty())
          openFile(path);
      },
      [this] { return !root_.isEmpty(); });
  add(
      edit, "edit.find", tr("Find and Replace"), QKeySequence::Find,
      [this] { showFind(); }, hasTab);
  add(
      edit, "edit.gotoLine", tr("Go to Line…"), QKeySequence("Ctrl+G"),
      [this] { goToLine(); }, hasTab);
  add(
      edit, "workspace.findInFiles", tr("Find in Files…"),
      QKeySequence("Ctrl+Shift+F"), [this] { showFindInFiles(); },
      [this] { return !root_.isEmpty(); });
  add(view, "view.palette", tr("Command Palette…"),
      QKeySequence("Ctrl+Shift+P"), [this] { commands_.palette(); });
  add(
      view, "view.split", tr("Toggle Split Editor"), QKeySequence("Ctrl+\\"),
      [this] { toggleSplit(current()); }, hasTab);
  add(view, "view.explorer", tr("Toggle Explorer"), QKeySequence("Ctrl+B"),
      [this] {
        sidebar_->togglePage(false);
        activity_->setActiveView(sidebar_->isHidden() ? QString{}
                                                      : "view.explorer");
      });
  add(view, "view.minimap", tr("Toggle Minimap"), {}, [this] {
    updateAppearance(theme_, !minimap_, settings_["themeOverrides"].toObject());
  });
  auto *textWrap = commands_.add("view.textWrap", tr("Text Wrap"), {}, [this] {
    updateTextWrap(!settings_["textWrap"].toBool(true));
  });
  textWrap->setCheckable(true);
  textWrap->setChecked(settings_["textWrap"].toBool(true));
  view->addAction(textWrap);
  add(view, "view.theme", tr("Choose Theme…"), {}, [this] { showSettings(); });
  add(edit, "workbench.settings", tr("Settings…"), QKeySequence("Ctrl+,"),
      [this] { showSettings(); });
  findChild<QAction *>("workbench.settings")
      ->setMenuRole(QAction::PreferencesRole);
  add(view, "view.terminal", tr("Toggle Terminal"), QKeySequence("Ctrl+`"),
      [this] { toggleTerminal(); });
  add(
      view, "view.git", tr("Toggle Source Control"), {},
      [this] {
        sidebar_->togglePage(true);
        activity_->setActiveView(sidebar_->isHidden() ? QString{} : "view.git");
      },
      [this] { return !root_.isEmpty(); });
  add(view, "view.results", tr("Toggle Language Results"), {},
      [this] { languageDock_->setVisible(!languageDock_->isVisible()); });
  auto language = [this] { return current() && current()->languageService; };
  add(
      tools, "language.complete", tr("Complete at Cursor"),
      QKeySequence("Ctrl+Space"),
      [this] { requestLanguage(LanguageAction::Completion); }, language);
  add(
      tools, "language.definition", tr("Go to Definition"), QKeySequence("F12"),
      [this] { requestLanguage(LanguageAction::Definition); }, language);
  add(
      tools, "language.references", tr("Find References"),
      QKeySequence("Shift+F12"),
      [this] { requestLanguage(LanguageAction::References); }, language);
  add(
      tools, "language.restart", tr("Restart Language Server"), {},
      [this] { lsp_->restart(); }, language);
}

void Workbench::requestLanguage(LanguageAction operation) {
  auto *tab = current();
  auto *view = tab->active;
  const auto bytes = view->textUtf8();
  tab->sync->stop();
  lsp_->changeDocument(tab->file.path, QString::fromUtf8(bytes));
  const int offset =
      QString::fromUtf8(bytes.left(view->cursorPosition())).size();
  if (operation == LanguageAction::Completion)
    lsp_->requestCompletion(tab->file.path, offset);
  else if (operation == LanguageAction::Definition)
    lsp_->requestDefinition(tab->file.path, offset);
  else
    lsp_->requestReferences(tab->file.path, offset);
}

void Workbench::syncWatchedFiles() {
  if (!fileWatcher_)
    return;
  QSet<QString> wantedFiles;
  QSet<QString> wantedDirs;
  for (int i = 0; i < tabs_->count(); ++i) {
    auto *tab = static_cast<DocumentTab *>(tabs_->widget(i));
    if (tab->file.path.isEmpty())
      continue;
    if (QFileInfo::exists(tab->file.path))
      wantedFiles.insert(tab->file.path);
    const QString dir = QFileInfo(tab->file.path).absolutePath();
    if (QFileInfo::exists(dir))
      wantedDirs.insert(dir);
  }
  for (auto it = watchedFileTimes_.begin(); it != watchedFileTimes_.end();) {
    if (!wantedFiles.contains(it.key())) {
      watchedFileSizes_.remove(it.key());
      it = watchedFileTimes_.erase(it);
    } else {
      ++it;
    }
  }
  for (const QString &path : wantedFiles) {
    if (watchedFileTimes_.contains(path))
      continue;
    QFileInfo info(path);
    info.refresh();
    watchedFileTimes_.insert(path, info.lastModified());
    watchedFileSizes_.insert(path, info.size());
  }
  const auto syncList = [this](const QStringList &current,
                               const QSet<QString> &wanted) {
    QStringList remove;
    for (const QString &path : current) {
      if (!wanted.contains(path))
        remove.append(path);
    }
    if (!remove.isEmpty())
      fileWatcher_->removePaths(remove);
    QStringList add;
    for (const QString &path : wanted) {
      if (!current.contains(path))
        add.append(path);
    }
    if (!add.isEmpty())
      fileWatcher_->addPaths(add);
  };
  syncList(fileWatcher_->files(), wantedFiles);
  syncList(fileWatcher_->directories(), wantedDirs);
}

void Workbench::pollWatchedFiles() {
  bool foundChange = false;
  for (int i = 0; i < tabs_->count(); ++i) {
    auto *tab = static_cast<DocumentTab *>(tabs_->widget(i));
    const QString path = tab->file.path;
    if (path.isEmpty())
      continue;
    QFileInfo info(path);
    info.refresh();
    if (!info.exists()) {
      if (!missingOnDiskPaths_.contains(path)) {
        pendingChangedFiles_.insert(path);
        foundChange = true;
      }
      continue;
    }
    if (missingOnDiskPaths_.contains(path) ||
        !watchedFileTimes_.contains(path) ||
        info.lastModified() != watchedFileTimes_.value(path) ||
        info.size() != watchedFileSizes_.value(path, -1)) {
      pendingChangedFiles_.insert(path);
      foundChange = true;
    }
  }
  if (foundChange)
    fileChangeTimer_->start();
}

void Workbench::processChangedFiles() {
  const QSet<QString> paths = std::exchange(pendingChangedFiles_, {});
  if (paths.isEmpty())
    return;
  bool anyReloaded = false;
  for (const QString &path : paths) {
    DocumentTab *target = nullptr;
    for (int i = 0; i < tabs_->count(); ++i) {
      auto *tab = static_cast<DocumentTab *>(tabs_->widget(i));
      if (tab->file.path == path) {
        target = tab;
        break;
      }
    }
    if (!target)
      continue;
    if (!QFileInfo::exists(path)) {
      externalConflictPaths_.remove(path);
      if (!missingOnDiskPaths_.contains(path)) {
        missingOnDiskPaths_.insert(path);
        target->fileMissing = true;
        updateTitle(target);
        report(tr("%1 was removed from disk; your open buffer is preserved")
                   .arg(QFileInfo(path).fileName()));
      }
      continue;
    }
    missingOnDiskPaths_.remove(path);
    target->fileMissing = false;
    updateTitle(target);
    if (!fileWatcher_->files().contains(path))
      fileWatcher_->addPath(path);
    FileState diskFile;
    QString error;
    if (!loadFile(path, diskFile, error))
      continue;
    QFileInfo info(path);
    info.refresh();
    watchedFileTimes_.insert(path, info.lastModified());
    watchedFileSizes_.insert(path, info.size());
    if (diskFile.diskHash == target->file.diskHash) {
      externalConflictPaths_.remove(path);
      continue;
    }
    if (target->primary->isModified()) {
      if (!externalConflictPaths_.contains(path)) {
        externalConflictPaths_.insert(path);
        report(tr("%1 changed on disk; your edits are preserved")
                   .arg(QFileInfo(path).fileName()));
      }
      continue;
    }
    externalConflictPaths_.remove(path);
    applyLoadedFile(target, std::move(diskFile), true);
    anyReloaded = true;
  }
  // QFileSystemWatcher may drop a file watch after an atomic replacement.
  // Rebuild the file and directory watches after every event, including
  // deletion, so a later recreation is observed as well.
  syncWatchedFiles();
  if (anyReloaded)
    sidebar_->refreshSourceControl();
}

void Workbench::applyLoadedFile(DocumentTab *tab, FileState file,
                                bool preserveCursor) {
  const qsizetype primaryLine = tab->primary->cursorLine();
  const qsizetype primaryColumn = tab->primary->cursorColumn();
  const qsizetype secondaryLine =
      tab->secondary ? tab->secondary->cursorLine() : 0;
  const qsizetype secondaryColumn =
      tab->secondary ? tab->secondary->cursorColumn() : 0;

  tab->primary->setTextUtf8(file.bytes);
  if (tab->secondary)
    tab->secondary->shareDocumentFrom(*tab->primary);
  file.bytes.clear();
  tab->file = std::move(file);
  tab->primary->setSavePoint();
  if (preserveCursor) {
    tab->primary->goToLineColumn(primaryLine, primaryColumn);
    if (tab->secondary)
      tab->secondary->goToLineColumn(secondaryLine, secondaryColumn);
  }
  if (tab->languageService)
    lsp_->changeDocument(tab->file.path,
                         QString::fromUtf8(tab->primary->textUtf8()));
  updateTitle(tab);
}
void Workbench::showFind() {
  if (!findDock_->widget()) {
    auto *bar = new QWidget;
    auto *row = new QHBoxLayout(bar);
    auto *find = new QLineEdit;
    auto *replace = new QLineEdit;
    auto *matchCase = new QCheckBox(tr("Match Case"));
    auto *wholeWord = new QCheckBox(tr("Whole Word"));
    find->setPlaceholderText(tr("Find"));
    replace->setPlaceholderText(tr("Replace with"));
    matchCase->setObjectName(QStringLiteral("findMatchCase"));
    wholeWord->setObjectName(QStringLiteral("findWholeWord"));
    row->addWidget(find);
    row->addWidget(replace);
    row->addWidget(matchCase);
    row->addWidget(wholeWord);
    auto button = [&](const QString &name, std::function<void()> fn) {
      auto *b = new QPushButton(name);
      row->addWidget(b);
      connect(b, &QPushButton::clicked, this, fn);
    };
    auto search = [this, find, matchCase, wholeWord](bool backward) {
      if (current() &&
          !current()->active->findNext(find->text(), backward,
                                       matchCase->isChecked(),
                                       wholeWord->isChecked()))
        report(tr("No match"));
    };
    connect(find, &QLineEdit::returnPressed, this, [search] { search(false); });
    button(tr("Previous"), [search] { search(true); });
    button(tr("Next"), [search] { search(false); });
    button(tr("Replace"), [this, find, replace, matchCase, wholeWord] {
      if (current())
        current()->active->replaceCurrent(find->text(), replace->text(),
                                          matchCase->isChecked(),
                                          wholeWord->isChecked());
    });
    button(tr("Replace All"), [this, find, replace, matchCase, wholeWord] {
      if (current())
        report(tr("%1 replacements")
                   .arg(current()->active->replaceAll(
                       find->text(), replace->text(), matchCase->isChecked(),
                       wholeWord->isChecked())));
    });
    findDock_->setWidget(bar);
  }
  findDock_->show();
  auto *field = findDock_->findChild<QLineEdit *>();
  field->setFocus();
  field->selectAll();
}
void Workbench::showFindInFiles() {
  searchDock_->show();
  searchDock_->raise();
  findInFiles_->focusQuery();
}
void Workbench::goToLine() {
  if (!current())
    return;
  auto *view = current()->active;
  const QString initial = QStringLiteral("%1:%2")
                              .arg(view->cursorLine() + 1)
                              .arg(view->cursorColumn() + 1);
  bool ok = false;
  const QString input = QInputDialog::getText(
      this, tr("Go to Line"), tr("Line or line:column:"), QLineEdit::Normal,
      initial, &ok);
  if (!ok || input.trimmed().isEmpty())
    return;
  const QStringList parts = input.trimmed().split(':');
  bool lineOk = false;
  const qsizetype line = parts.value(0).toLongLong(&lineOk);
  if (!lineOk || line < 1)
    return;
  bool colOk = false;
  const qsizetype column =
      parts.size() > 1 ? parts.value(1).toLongLong(&colOk) : 1;
  view->goToLineColumn(line - 1, colOk && column >= 1 ? column - 1 : 0);
  view->setFocus();
}
void Workbench::configureProjectTasks() {
  if (root_.isEmpty())
    return;
  const auto tasks = readJson(storagePath("project-tasks.json"));
  const auto project = tasks.value(root_).toObject();
  QDialog dialog(this);
  dialog.setWindowTitle(tr("Configure Project Tasks"));
  auto *layout = new QFormLayout(&dialog);
  auto *build = new QLineEdit(project.value("build").toString(), &dialog);
  auto *run = new QLineEdit(project.value("run").toString(), &dialog);
  auto *directory = new QLineEdit(project.value("directory").toString(), &dialog);
  build->setObjectName("projectBuildCommand");
  run->setObjectName("projectRunCommand");
  directory->setObjectName("projectWorkingDirectory");
  directory->setPlaceholderText(tr("Workspace folder"));
  layout->addRow(tr("Build command:"), build);
  layout->addRow(tr("Run command:"), run);
  layout->addRow(tr("Working directory:"), directory);
  auto *hint = new QLabel(tr("Commands run in your shell. A relative working directory is resolved from the workspace."), &dialog);
  hint->setWordWrap(true);
  layout->addRow(hint);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  layout->addRow(buttons);
  if (dialog.exec() != QDialog::Accepted)
    return;
  auto updated = tasks;
  updated.insert(root_, QJsonObject{{"build", build->text()}, {"run", run->text()},
                                   {"directory", directory->text()}});
  QString error;
  if (!writeJson(storagePath("project-tasks.json"), updated, error))
    report(error);
}

void Workbench::runProjectTask(const QString &kind) {
  const auto project = readJson(storagePath("project-tasks.json")).value(root_).toObject();
  const QString command = project.value(kind).toString().trimmed();
  if (command.isEmpty()) {
    report(tr("Configure a %1 command in Tools → Configure Project Tasks.").arg(kind));
    return;
  }
  const QString requested = project.value("directory").toString().trimmed();
  const QString directory = requested.isEmpty() ? root_ : QDir(root_).absoluteFilePath(requested);
  if (!QFileInfo(directory).isDir()) {
    report(tr("Project task directory does not exist: %1").arg(directory));
    return;
  }
  if (!terminalDock_->isVisible())
    toggleTerminal();
  if (terminal_)
    terminal_->sendCommand("(\ncd " + shellQuote(directory) + " || exit\n" + command + "\n)");
}

void Workbench::runFile() {
  auto *tab = current();
  if (!tab || ((tab->file.path.isEmpty() || tab->primary->isModified()) && !save(tab)))
    return;
  const QString path = tab->file.path;
  const QString ext = QFileInfo(path).suffix().toLower();
  const QString quoted = shellQuote(path);
  QString command;
  if (ext == "py")
    command = "python3 " + quoted;
  else if (ext == "js" || ext == "mjs" || ext == "cjs")
    command = "node " + quoted;
  else if (ext == "sh")
    command = "sh " + quoted;
  else if (ext == "c" || ext == "cpp" || ext == "cc" || ext == "cxx") {
    const QString compiler = ext == "c" ? "cc" : "c++";
    command = "( nebula_exe=$(mktemp \"${TMPDIR:-/tmp}/nebula-run.XXXXXX\") || exit; "
              "trap 'rm -f \"$nebula_exe\"' EXIT; " + compiler + " " + quoted +
              " -o \"$nebula_exe\" && \"$nebula_exe\" )";
  } else {
    report(tr("Run supports Python, JavaScript, shell, C, and C++ files."));
    return;
  }
  if (!terminalDock_->isVisible())
    toggleTerminal();
  if (terminal_)
    terminal_->sendCommand(command);
}

void Workbench::toggleLiveServer() {
  if (liveServer_) {
    liveServer_->kill();
    liveServer_->deleteLater();
    liveServer_ = nullptr;
    findChild<QAction *>("run.liveServer")->setText(tr("Start Live Server"));
    report(tr("Live Server stopped"));
    return;
  }
  auto *tab = current();
  if (!tab || ((tab->file.path.isEmpty() || tab->primary->isModified()) && !save(tab)))
    return;
  const QFileInfo file(tab->file.path);
  if (file.suffix().compare("html", Qt::CaseInsensitive) != 0 &&
      file.suffix().compare("htm", Qt::CaseInsensitive) != 0) {
    report(tr("Open an HTML file to start Live Server."));
    return;
  }
  const QString base = !root_.isEmpty() &&
      (file.absoluteFilePath().startsWith(root_ + '/')) ? root_ : file.absolutePath();
  QFile script(":/nebula/live_server.py");
  if (!script.open(QIODevice::ReadOnly)) {
    report(tr("Live Server script is unavailable."));
    return;
  }
  auto *process = new QProcess(this);
  liveServer_ = process;
  findChild<QAction *>("run.liveServer")->setText(tr("Stop Live Server"));
  const QString relative = QDir(base).relativeFilePath(file.absoluteFilePath());
  connect(process, &QProcess::readyReadStandardOutput, this, [this, process, relative] {
    if (!process->canReadLine())
      return;
    bool ok = false;
    const int port = QString::fromUtf8(process->readLine()).trimmed().toInt(&ok);
    if (!ok)
      return;
    QUrl url;
    url.setScheme("http");
    url.setHost("127.0.0.1");
    url.setPort(port);
    url.setPath('/' + relative);
    QDesktopServices::openUrl(url);
    report(tr("Live Server running at %1").arg(url.toString()));
  });
  connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError) {
    if (liveServer_ == process) {
      report(tr("Live Server could not start: %1").arg(process->errorString()));
      liveServer_ = nullptr;
      findChild<QAction *>("run.liveServer")->setText(tr("Start Live Server"));
      process->deleteLater();
    }
  });
  connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
          [this, process](int, QProcess::ExitStatus) {
            if (liveServer_ == process) {
              liveServer_ = nullptr;
              findChild<QAction *>("run.liveServer")->setText(tr("Start Live Server"));
              report(tr("Live Server stopped"));
              process->deleteLater();
            }
          });
  process->start("python3", {"-u", "-c", QString::fromUtf8(script.readAll()), base});
}

void Workbench::toggleTerminal() {
  if (terminalDock_->isVisible()) {
    terminalDock_->hide();
    return;
  }
  if (!terminal_) {
    terminal_ = new TerminalSession(root_.isEmpty() ? QDir::homePath() : root_,
                                    terminalDock_);
    terminal_->setDarkTheme(currentTheme()["dark"].toBool());
    terminalDock_->setWidget(terminal_);
    connect(terminal_, &TerminalSession::finished, this, [this] {
      terminalDock_->hide();
      terminal_->deleteLater();
      terminal_ = nullptr;
    });
    if (!terminal_->start(settings_["shell"].toString())) {
      report(terminal_->errorString());
      delete terminal_;
      terminal_ = nullptr;
      return;
    }
  }
  terminalDock_->show();
  terminal_->setFocus();
  commands_.refresh();
}
QJsonObject Workbench::currentTheme() const {
  return loadTheme(theme_, settings_["themeOverrides"].toObject());
}

void Workbench::showSettings() {
  AppearanceDialog dialog(theme_, minimap_,
                          settings_["themeOverrides"].toObject(), this);
  dialog.setPalette(palette());
  if (dialog.exec() == QDialog::Accepted)
    updateAppearance(dialog.themeName(), dialog.minimapVisible(),
                     dialog.themeOverrides());
}

void Workbench::updateTextWrap(bool enabled) {
  const QString path = storagePath("settings.json");
  auto updated = readJson(path);
  updated["textWrap"] = enabled;
  QString error;
  if (!writeJson(path, updated, error)) {
    findChild<QAction *>("view.textWrap")->setChecked(
        settings_["textWrap"].toBool(true));
    QMessageBox::warning(this, tr("Cannot Save Settings"), error);
    return;
  }
  for (auto *widget : QApplication::topLevelWidgets()) {
    if (auto *window = dynamic_cast<Workbench *>(widget)) {
      window->settings_["textWrap"] = enabled;
      window->findChild<QAction *>("view.textWrap")->setChecked(enabled);
      for (auto *editor : window->editorArea_->findChildren<EditorView *>())
        editor->setTextWrapEnabled(enabled);
    }
  }
}

void Workbench::updateAppearance(const QString &theme, bool minimap,
                                 const QJsonObject &overrides) {
  const QString path = storagePath("settings.json");
  auto updated = readJson(path);
  updated["theme"] = theme;
  updated["minimap"] = minimap;
  updated["themeOverrides"] = overrides;
  QString error;
  if (!writeJson(path, updated, error)) {
    QMessageBox::warning(this, tr("Cannot Save Settings"), error);
    return;
  }
  for (auto *widget : QApplication::topLevelWidgets()) {
    if (auto *window = dynamic_cast<Workbench *>(widget)) {
      window->settings_ = updated;
      window->theme_ = theme;
      window->minimap_ = minimap;
      window->applyTheme();
    }
  }
}
void Workbench::applyTheme() {
  auto obj = currentTheme();
  auto theme = colors(obj);
  QPalette p = palette();
  QColor panel(obj["panel"].toString());
  for (auto role :
       {QPalette::Window, QPalette::Button, QPalette::AlternateBase})
    p.setColor(role, panel);
  for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText,
                    QPalette::HighlightedText})
    p.setColor(role, theme.foreground);
  p.setColor(QPalette::Base, theme.background);
  p.setColor(QPalette::Highlight, theme.selection);
  p.setColor(QPalette::PlaceholderText, theme.muted);
  const QColor sidebarText =
      panel.lightnessF() > 0.52 ? QColor("#333333") : QColor("#eeeeee");
  const QColor accent =
      obj["dark"].toBool() ? QColor("#1683cf") : QColor("#0068b5");
  p.setColor(QPalette::WindowText, sidebarText);
  p.setColor(QPalette::ButtonText, sidebarText);
  setPalette(p);
  sidebar_->setColors(panel, sidebarText, accent);
  activity_->setColors(panel, sidebarText, accent);
  if (auto *toolbar = findChild<QToolBar *>("runToolbar"))
    toolbar->setStyleSheet(QStringLiteral(
        "QToolBar { background: %1; border: 0; spacing: 5px; padding: 4px 8px; }"
        "QToolButton { color: %2; background: transparent; border: 0; "
        "border-radius: 4px; padding: 5px 10px; }"
        "QToolButton:hover { background: %3; }")
        .arg(panel.name(), sidebarText.name(), theme.selection.name()));
  updatePaneStyles();

  for (auto *v : editorArea_->findChildren<EditorView *>()) {
    v->setTheme(theme);
    v->setMinimapVisible(minimap_);
  }
  if (terminal_)
    terminal_->setDarkTheme(obj["dark"].toBool());
}
void Workbench::restoreSession(bool restoreWindowGeometry) {
  auto data = readJson(sessionPath(root_));
  const auto terminalArea = Qt::DockWidgetArea(
      data["terminalArea"].toInt(Qt::BottomDockWidgetArea));
  switch (terminalArea) {
  case Qt::TopDockWidgetArea:
  case Qt::RightDockWidgetArea:
  case Qt::BottomDockWidgetArea:
  case Qt::LeftDockWidgetArea:
    addDockWidget(terminalArea, terminalDock_);
    break;
  default:
    addDockWidget(Qt::BottomDockWidgetArea, terminalDock_);
    break;
  }
  for (const auto &entry : data["tabs"].toArray()) {
    const auto obj = entry.toObject();
    const auto path = obj["path"].toString();
    if (path.isEmpty() || !openFile(path))
      continue;
    auto *tab = static_cast<DocumentTab *>(tabs_->currentWidget());
    tab->primary->setCursorPosition(obj["cursor"].toInteger());
    if (obj["split"].toBool()) {
      if (obj["pinned"].toBool())
        pinSplit(tab, obj["splitLeft"].toBool());
      else
        splitTab(tab, obj["splitLeft"].toBool());
      tab->secondary->setCursorPosition(obj["secondCursor"].toInteger());
      auto *splitter = tab == pinnedTab_ ? editorArea_ : tab;
      splitter->restoreState(
          QByteArray::fromBase64(obj["sizes"].toString().toLatin1()));
      if (!obj["focusSecond"].toBool())
        tab->active = tab->primary;
    }
  }
  const auto selected = data["active"].toString();
  for (int i = 0; i < tabs_->count(); ++i) {
    auto *tab = static_cast<DocumentTab *>(tabs_->widget(i));
    if (tab->file.path == selected) {
      tabs_->setCurrentIndex(i);
      auto *view = tab == pinnedTab_ ? tab->primary : tab->active;
      view->setFocus();
      break;
    }
  }
  if (pinnedTab_ && data["pinnedFocused"].toBool()) {
    pinnedTab_->active = pinnedTab_->secondary;
    pinnedFocused_ = true;
    pinnedTab_->secondary->setFocus();
    updateTitle(pinnedTab_);
  }
  if (restoreWindowGeometry)
    restoreGeometry(
        QByteArray::fromBase64(data["geometry"].toString().toLatin1()));
}
void Workbench::rememberSession() {
  if (!rememberWorkspace_)
    return;
  QJsonArray files;
  for (int i = 0; i < tabs_->count(); ++i) {
    auto *tab = static_cast<DocumentTab *>(tabs_->widget(i));
    if (tab->file.path.isEmpty())
      continue;
    files.append(QJsonObject{
        {"path", tab->file.path},
        {"cursor", qint64(tab->primary->cursorPosition())},
        {"split", tab->secondary != nullptr},
        {"pinned", tab == pinnedTab_},
        {"splitLeft", tab == pinnedTab_
                          ? pinnedLeft_
                          : tab->secondary && tab->indexOf(tab->secondary) == 0},
        {"secondCursor",
         qint64(tab->secondary ? tab->secondary->cursorPosition() : 0)},
        {"focusSecond", tab->secondary && tab->active == tab->secondary},
        {"sizes", QString::fromLatin1((tab == pinnedTab_ ? editorArea_ : tab)
                                  ->saveState().toBase64())}});
  }
  auto *selected = static_cast<DocumentTab *>(tabs_->currentWidget());
  QString error;
  if (!writeJson(sessionPath(root_),
                 {{"tabs", files},
                  {"terminalArea", int(dockWidgetArea(terminalDock_))},
                  {"active", selected ? selected->file.path : QString()},
                  {"pinnedFocused", pinnedFocused_},
                  {"geometry", QString::fromLatin1(saveGeometry().toBase64())}},
                 error))
    report(error);
  if (!root_.isEmpty()) {
    auto recent = readJson(storagePath("recent.json"))["folders"].toArray();
    QJsonArray folders{root_};
    for (const auto &v : recent)
      if (v.toString() != root_ && folders.size() < 12)
        folders.append(v);
    if (!writeJson(storagePath("recent.json"), {{"folders", folders}}, error))
      report(error);
  }
}
bool Workbench::canCloseTabs() {
  for (int i = 0; i < tabs_->count(); ++i) {
    if (!canClose(static_cast<DocumentTab *>(tabs_->widget(i))))
      return false;
  }
  return true;
}

void Workbench::closeEvent(QCloseEvent *event) {
  if (!canCloseTabs()) {
    event->ignore();
    return;
  }
  rememberSession();
  QMainWindow::closeEvent(event);
}
} // namespace nebula
