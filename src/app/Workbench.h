#pragma once

#include "Commands.h"
#include "workspace/Workspace.h"
#include <QMainWindow>
#include <QDateTime>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QSplitter>

class QLabel;
class QFileSystemModel;
class QFileSystemWatcher;
class QTreeView;
class QDockWidget;
class QTabWidget;
class QTimer;
class QProcess;
namespace nebula {
class EditorView;
class Sidebar;
class ActivityBar;
class LspClient;
class LspPanel;
class FindInFilesPanel;
class TerminalSession;
class DocumentTab : public QSplitter {
public:
  FileState file;
  EditorView *primary = nullptr;
  EditorView *secondary = nullptr;
  EditorView *active = nullptr;
  QTimer *sync = nullptr;
  bool languageService = false;
  bool fileMissing = false;
};

class Workbench final : public QMainWindow {
public:
  explicit Workbench(const QString &root);
  ~Workbench() override;
  static Workbench *openWorkspace(const QString &path);
  bool switchWorkspace(const QString &path);
  bool openFile(const QString &path);

protected:
  bool eventFilter(QObject *object, QEvent *event) override;
  void closeEvent(QCloseEvent *event) override;

private:
  Workbench(const QString &root, bool restoreWorkspace);
  DocumentTab *current() const;
  DocumentTab *createTab(FileState file);
  void attachTab(DocumentTab *tab);
  void bindView(DocumentTab *tab, EditorView *editor);
  void toggleSplit(DocumentTab *tab);
  void splitTab(DocumentTab *tab, bool left);
  void pinSplit(DocumentTab *tab, bool left);
  void unpinSplit(bool keepSplit = false);
  void showTabMenu(const QPoint &position);
  void showPinnedTabMenu(const QPoint &position);
  void moveTabToNewWindow(DocumentTab *tab);
  void updateTitle(DocumentTab *tab);
  void updateStatus();
  void updatePaneStyles();
  bool save(DocumentTab *tab);
  bool canClose(DocumentTab *tab);
  void closeTab(int index);
  bool canCloseTabs();
  void restoreSession(bool restoreWindowGeometry);
  void rememberSession();
  void setupCommands();
  void applyTheme();
  void showSettings();
  void updateTextWrap(bool enabled);
  void updateAppearance(const QString &theme, bool minimap,
                        const QJsonObject &overrides);
  QJsonObject currentTheme() const;
  void showFind();
  void showFindInFiles();
  void goToLine();
  void toggleTerminal();
  void runFile();
  void configureProjectTasks();
  void runProjectTask(const QString &kind);
  void toggleLiveServer();
  void updateLanguage(DocumentTab *tab);
  enum class LanguageAction { Completion, Definition, References };
  void requestLanguage(LanguageAction operation);
  void syncWatchedFiles();
  void pollWatchedFiles();
  void processChangedFiles();
  void applyLoadedFile(DocumentTab *tab, FileState file, bool preserveCursor);
  void report(const QString &message);
  QString root_;
  QString theme_;
  QJsonObject settings_;
  Commands commands_;
  QTabWidget *tabs_;
  QLabel *documentStatus_ = nullptr;
  QSplitter *editorArea_;
  QTabWidget *pinnedPane_ = nullptr;
  DocumentTab *pinnedTab_ = nullptr;
  bool pinnedLeft_ = false;
  bool pinnedFocused_ = false;
  QDockWidget *terminalDock_;
  Sidebar *sidebar_;
  ActivityBar *activity_;
  QDockWidget *languageDock_;
  QDockWidget *findDock_;
  QDockWidget *searchDock_;
  QFileSystemWatcher *fileWatcher_ = nullptr;
  TerminalSession *terminal_ = nullptr;
  QProcess *liveServer_ = nullptr;

  QTimer *fileChangeTimer_ = nullptr;
  QTimer *filePollTimer_ = nullptr;
  QSet<QString> pendingChangedFiles_;
  QSet<QString> missingOnDiskPaths_;
  QSet<QString> externalConflictPaths_;
  QHash<QString, QDateTime> watchedFileTimes_;
  QHash<QString, qint64> watchedFileSizes_;
  LspClient *lsp_;
  LspPanel *language_;
  FindInFilesPanel *findInFiles_;
  bool minimap_ = false;
  bool rememberWorkspace_ = true;
};
} // namespace nebula
