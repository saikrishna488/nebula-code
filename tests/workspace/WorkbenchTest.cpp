#include "app/Workbench.h"
#include "app/Theme.h"
#include "editor/EditorView.h"
#include "terminal/TerminalSession.h"
#include <QAction>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileSystemModel>
#include <QTreeView>
#include <QTreeWidget>
#include <algorithm>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QProcess>
#include <QSaveFile>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLabel>
#include <QGraphicsOpacityEffect>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QSaveFile>
#include <QStatusBar>
#include <QSpinBox>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>

using namespace nebula;
class WorkbenchTest : public QObject {
  Q_OBJECT
private slots:
  void projectTasksAreSavedPerWorkspace() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    Workbench window(dir.path());
    auto *configure = window.findChild<QAction *>("tasks.configure");
    QVERIFY(configure);
    QTimer::singleShot(0, [&] {
      auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      dialog->findChild<QLineEdit *>("projectBuildCommand")->setText("cmake --build build");
      dialog->findChild<QLineEdit *>("projectRunCommand")->setText("./app --verbose");
      dialog->findChild<QLineEdit *>("projectWorkingDirectory")->setText("build");
      dialog->accept();
    });
    configure->trigger();
    const auto project = readJson(storagePath("project-tasks.json"))
                             .value(QFileInfo(dir.path()).canonicalFilePath()).toObject();
    QCOMPARE(project.value("build").toString(), QString("cmake --build build"));
    QCOMPARE(project.value("run").toString(), QString("./app --verbose"));
    QCOMPARE(project.value("directory").toString(), QString("build"));
  }

  void textWrapPreferenceIsSharedAndPersistent() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    Workbench first(dir.path());
    Workbench second(dir.path());
    auto *action = first.findChild<QAction *>("view.textWrap");
    auto *otherAction = second.findChild<QAction *>("view.textWrap");
    QVERIFY(action && otherAction);
    QVERIFY(action->isCheckable());
    QVERIFY(action->isChecked());
    QVERIFY(otherAction->isChecked());

    action->trigger();
    QVERIFY(!action->isChecked());
    QVERIFY(!otherAction->isChecked());
    QCOMPARE(readJson(storagePath("settings.json")).value("textWrap"),
             QJsonValue(false));

    Workbench reopened(dir.path());
    auto *reopenedAction = reopened.findChild<QAction *>("view.textWrap");
    QVERIFY(reopenedAction);
    QVERIFY(!reopenedAction->isChecked());
    otherAction->trigger();
    QVERIFY(action->isChecked());
    QVERIFY(reopenedAction->isChecked());
  }

  void documentStatusAndTabHover() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    QFile file(dir.filePath("sample.py"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("first\r\nsecond\r\n");
    file.close();
    Workbench window(dir.path());
    window.show();
    QVERIFY(window.openFile(file.fileName()));
    auto *status = window.findChild<QLabel *>("documentStatus");
    QVERIFY(status);
    QVERIFY(status->text().contains("Python"));
    QVERIFY(status->text().contains("CRLF"));
    QVERIFY(status->text().contains("UTF-8"));
    QVERIFY(status->text().contains("Spaces: 4"));
    auto *tabs = window.findChild<QTabWidget *>();
    QVERIFY(tabs);
    auto *bar = tabs->tabBar();
    const int index = tabs->currentIndex();
    QWidget *close = bar->tabButton(index, QTabBar::RightSide);
    if (!close) close = bar->tabButton(index, QTabBar::LeftSide);
    QVERIFY(close);
    auto *effect = qobject_cast<QGraphicsOpacityEffect *>(close->graphicsEffect());
    QVERIFY(effect);
    QTest::mouseMove(bar, bar->tabRect(index).center());
    QCOMPARE(effect->opacity(), 1.0);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(bar, &leave);
    QCOMPARE(effect->opacity(), 1.0); // Keep the active tab's close action visible.
  }

  void displaysCredits() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    Workbench window(dir.path());
    auto *action = window.findChild<QAction *>("help.credits");
    QVERIFY(action);
    QString text;
    QTimer::singleShot(0, &window, [&] {
      auto *dialog = window.findChild<QMessageBox *>();
      if (dialog) {
        text = dialog->text();
        dialog->accept();
      }
    });
    action->trigger();
    QVERIFY(text.contains("@saikrishna488"));
    QVERIFY(text.contains("@Rakshith4529"));
    QVERIFY(text.contains("Codex (GPT-6.2 Sol)"));
  }

  void clipboardShortcutsFollowFocus() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    QString error;
    QVERIFY(writeJson(storagePath("settings.json"), {{"shell", "/bin/sh"}},
                      error));
    Workbench window(dir.path());
    window.show();
    window.activateWindow();
    auto *editor = window.findChild<EditorView *>();
    QVERIFY(editor);
    editor->setTextUtf8("Copy from the editor");
    editor->selectAll();
    editor->setFocus();
    QTRY_COMPARE(QApplication::focusWidget(), editor->focusProxy());
    QTest::keySequence(editor->focusProxy(), QKeySequence::Copy);
    QCOMPARE(QApplication::clipboard()->text(), QString("Copy from the editor"));

    window.findChild<QAction *>("view.terminal")->trigger();
    auto *dock = window.findChild<QDockWidget *>("Terminal");
    auto *terminal = dock->findChild<TerminalSession *>();
    QVERIFY(terminal);
    auto *copy = window.findChild<QAction *>("edit.copy");
    QSignalSpy copied(copy, &QAction::triggered);
    const auto copyFromTerminal = [&](QWidget *activeWindow, int count) {
      activeWindow->activateWindow();
      terminal->setFocus();
      QTRY_VERIFY(terminal->isAncestorOf(QApplication::focusWidget()));
      QVERIFY(copy->isEnabled());
      QWidget *focus = QApplication::focusWidget();
      QTest::keySequence(focus, QKeySequence::Copy);
      QCOMPARE(copied.count(), count);
    };
    copyFromTerminal(&window, 1);
    window.findChild<QAction *>("view.terminal")->trigger();
    window.findChild<QAction *>("view.terminal")->trigger();
    copyFromTerminal(&window, 2);
  }

  void sidebarAppearanceAndTerminal() {
    QTemporaryDir dir;
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    QString error;
    QVERIFY(
        writeJson(storagePath("settings.json"), {{"shell", "/bin/sh"}}, error));
    Workbench window(dir.path());
    window.show();
    QCoreApplication::processEvents();
    auto *sidebar = window.findChild<QDockWidget *>("WorkspaceSidebar");
    QVERIFY(sidebar && sidebar->isVisible());
    auto *rail = window.findChild<QToolBar *>("nebulaActivityBar");
    QVERIFY(rail && rail->isVisible());
    QVERIFY(window.toolBarArea(rail) == Qt::LeftToolBarArea);
    QCOMPARE(sidebar->palette().window().color(), QColor("#f3f3f3"));
    auto clickRail = [&](const QString &name) {
      for (auto *button : rail->findChildren<QToolButton *>())
        if (button->accessibleName() == name) {
          button->click();
          return true;
        }
      return false;
    };
    QVERIFY(clickRail("Explorer"));
    QVERIFY(sidebar->isHidden());
    QVERIFY(clickRail("Source Control"));
    QVERIFY(sidebar->isVisible());
    QVERIFY(clickRail("Explorer"));
    QVERIFY(sidebar->isVisible());
    Workbench second(dir.path());
    auto setDark = [](bool save) {
      auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto *theme = dialog->findChild<QComboBox *>();
      theme->setCurrentIndex(theme->findData("dark"));
      dialog->findChild<QSpinBox *>()->setValue(15);
      dialog->findChild<QCheckBox *>()->setChecked(false);
      if (save)
        dialog->accept();
      else
        dialog->reject();
    };
    QTimer::singleShot(0, &window, [setDark] { setDark(false); });
    QVERIFY(clickRail("Settings"));
    QVERIFY(!readJson(storagePath("settings.json")).contains("theme"));
    QTimer::singleShot(0, &window, [setDark] { setDark(true); });
    QVERIFY(clickRail("Settings"));
    const auto stored = readJson(storagePath("settings.json"));
    QCOMPARE(stored["theme"].toString(), "dark");
    QCOMPARE(stored["shell"].toString(), "/bin/sh");
    QVERIFY(!stored["minimap"].toBool(true));
    QCOMPARE(stored["themeOverrides"]
                 .toObject()["dark"]
                 .toObject()["pointSize"]
                 .toInt(),
             15);
    QCOMPARE(second.palette().base().color(), QColor("#1f1f1f"));
    QVERIFY(clickRail("Terminal"));
    auto *dock = window.findChild<QDockWidget *>("Terminal");
    QVERIFY(dock && dock->isVisible());
    QVERIFY(window.dockWidgetArea(dock) == Qt::BottomDockWidgetArea);
    QPointer<TerminalSession> shell = dock->findChild<TerminalSession *>();
    QVERIFY(shell);
    const auto features = dock->features();
    QVERIFY(!features.testFlag(QDockWidget::DockWidgetFloatable));
    QVERIFY(!features.testFlag(QDockWidget::DockWidgetMovable));
    const std::pair<const char *, Qt::DockWidgetArea> placements[] = {
        {"Move to Top", Qt::TopDockWidgetArea},
        {"Move to Right", Qt::RightDockWidgetArea},
        {"Move to Bottom", Qt::BottomDockWidgetArea},
        {"Move to Left", Qt::LeftDockWidgetArea}};
    for (const auto &[title, area] : placements) {
      QAction *placement = nullptr;
      for (auto *action : dock->findChildren<QAction *>())
        if (action->text() == title)
          placement = action;
      QVERIFY(placement);
      placement->trigger();
      QVERIFY(!dock->isFloating());
      QCOMPARE(window.dockWidgetArea(dock), area);
      QCOMPARE(dock->widget(), shell.data());
    }
    dock->close();
    QTRY_VERIFY(shell.isNull());
  }

  void tabMenuSplitsAndMovesLiveDocument() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    Workbench window(dir.path());
    window.show();
    auto *tabs = window.findChild<QTabWidget *>();
    auto *tab = static_cast<DocumentTab *>(tabs->currentWidget());
    QVERIFY(tab);
    tab->primary->replaceRange(0, 0, "Unsaved edit");
    const auto choose = [&](const QString &label) {
      bool triggered = false;
      QTimer::singleShot(0, &window, [&] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu)
          return;
        for (auto *action : menu->actions()) {
          if (action->text() != label)
            continue;
          menu->close();
          action->trigger();
          triggered = true;
          return;
        }
        menu->close();
      });
      auto *bar = tabs->tabBar();
      emit bar->customContextMenuRequested(bar->tabRect(0).center());
      QVERIFY(triggered);
    };
    auto *editorArea = qobject_cast<QSplitter *>(window.centralWidget());
    QVERIFY(editorArea);
    choose("Split Left");
    auto *pane = qobject_cast<QTabWidget *>(editorArea->widget(0));
    QVERIFY(pane);
    QCOMPARE(pane->currentWidget(), tab->secondary);
    QCOMPARE(pane->tabText(0), tabs->tabText(0));
    QCOMPARE(tab->secondary->textUtf8(), QByteArray("Unsaved edit"));
    choose("Split Right");
    QCOMPARE(editorArea->widget(1), pane);
    QFile other(dir.filePath("other.txt"));
    QVERIFY(other.open(QIODevice::WriteOnly));
    QCOMPARE(other.write("Other file"), 10);
    other.close();
    QVERIFY(window.openFile(other.fileName()));
    auto *opened = static_cast<DocumentTab *>(tabs->currentWidget());
    QVERIFY(opened != tab);
    QCOMPARE(opened->primary->textUtf8(), QByteArray("Other file"));
    QCOMPARE(editorArea->widget(1), pane);
    QVERIFY(tab->secondary->isVisible());
    QCOMPARE(tab->secondary->textUtf8(), QByteArray("Unsaved edit"));
    auto *close = pane->tabBar()->tabButton(0, QTabBar::RightSide);
    if (!close)
      close = pane->tabBar()->tabButton(0, QTabBar::LeftSide);
    QVERIFY(close && close->isVisible());
    QTest::mouseClick(close, Qt::LeftButton);
    QCOMPARE(editorArea->count(), 1);
    QVERIFY(!tab->secondary);
    QCOMPARE(tabs->currentWidget(), opened);
    QCOMPARE(tab->primary->textUtf8(), QByteArray("Unsaved edit"));
    choose("Split Right");
    choose("Move to New Window");
    auto *destination = dynamic_cast<Workbench *>(tab->window());
    QVERIFY(destination && destination != &window);
    QCOMPARE(destination->findChild<QTabWidget *>()->currentWidget(), tab);
    QVERIFY(tabs->currentWidget() != tab);
    QCOMPARE(tab->primary->textUtf8(), QByteArray("Unsaved edit"));
    QVERIFY(tab->primary->isModified());
    tab->secondary->undo();
    QCOMPARE(tab->primary->textUtf8(), QByteArray());
    QVERIFY(destination->close());

    choose("Split Right");
    QFile third(dir.filePath("third.txt"));
    QVERIFY(third.open(QIODevice::WriteOnly));
    third.close();
    QVERIFY(window.openFile(third.fileName()));
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    QVERIFY(window.close());

    Workbench restored(dir.path());
    restored.show();
    auto *restoredArea = qobject_cast<QSplitter *>(restored.centralWidget());
    QVERIFY(restoredArea);
    QCOMPARE(restoredArea->count(), 2);
    auto *restoredPane = qobject_cast<QTabWidget *>(restoredArea->widget(1));
    QVERIFY(restoredPane);
    QCOMPARE(restoredPane->tabText(0), QString("other.txt"));
    auto *right = qobject_cast<EditorView *>(restoredPane->currentWidget());
    QVERIFY(right && right->isVisible());
    QCOMPARE(right->textUtf8(), QByteArray("Other file"));
    auto *restoredTabs = qobject_cast<QTabWidget *>(restoredArea->widget(0));
    QVERIFY(restoredTabs);
    auto *selected = static_cast<DocumentTab *>(restoredTabs->currentWidget());
    QCOMPARE(selected->file.path, normalizedPath(third.fileName()));

    // Splitting an inactive tab keeps the current tab active in tabs_ and
    // cleanly replaces any previous pinned split without leaving a zombie split.
    auto *otherTab = static_cast<DocumentTab *>(restoredTabs->widget(0));
    QVERIFY(otherTab && otherTab != selected);
    QVERIFY(otherTab->secondary);
    const auto chooseRestored = [&](int tabIndex, const QString &label) {
      bool triggered = false;
      QTimer::singleShot(0, &restored, [&] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu)
          return;
        for (auto *action : menu->actions()) {
          if (action->text() != label)
            continue;
          menu->close();
          action->trigger();
          triggered = true;
          return;
        }
        menu->close();
      });
      auto *bar = restoredTabs->tabBar();
      emit bar->customContextMenuRequested(bar->tabRect(tabIndex).center());
      QVERIFY(triggered);
    };
    chooseRestored(restoredTabs->indexOf(selected), "Split Left");
    QCOMPARE(restoredTabs->currentWidget(), selected);
    QVERIFY(!otherTab->secondary);
    QVERIFY(selected->secondary);
    restoredPane = qobject_cast<QTabWidget *>(restoredArea->widget(0));
    QVERIFY(restoredPane);
    QCOMPARE(restoredPane->currentWidget(), selected->secondary);

    // Selecting a different tab in tabs_ then splitting an inactive tab keeps
    // the active tab in tabs_ unchanged, and closing from the pinned pane
    // only closes the split and keeps the document open.
    restoredTabs->setCurrentWidget(otherTab);
    chooseRestored(restoredTabs->indexOf(selected), "Split Right");
    QCOMPARE(restoredTabs->currentWidget(), otherTab);
    QVERIFY(selected->secondary);
    selected->secondary->setFocus();
    QApplication::processEvents();
    restored.findChild<QAction *>("file.close")->trigger();
    QVERIFY(!selected->secondary);
    QCOMPARE(restoredArea->count(), 1);
    QCOMPARE(restoredTabs->count(), 2);
  }

  void sessionAndConflicts() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    QCoreApplication::setOrganizationName("NebulaFixture");
    QCoreApplication::setApplicationName(dir.path().section('/', -1));
    auto path = dir.filePath("sample.txt");
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("abc\r\n");
    f.close();
    auto *window = new Workbench(dir.path());
    window->show();
    QVERIFY(window->openFile(path));
    window->findChild<QAction *>("view.split")->trigger();
    auto *tabs = window->findChild<QTabWidget *>();
    auto *tab = static_cast<DocumentTab *>(tabs->currentWidget());
    QVERIFY(tab->secondary);
    tab->insertWidget(0, tab->secondary);
    window->addDockWidget(Qt::TopDockWidgetArea,
                          window->findChild<QDockWidget *>("Terminal"));
    tab->primary->replaceRange(0, 3, "updated");
    QCOMPARE(tab->secondary->textUtf8(), "updated\r\n");
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("other\n");
    f.close();
    QTimer::singleShot(0, window, [] {
      if (auto *box =
              qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
        box->done(QMessageBox::Cancel);
    });
    window->findChild<QAction *>("file.save")->trigger();
    QVERIFY(tab->primary->isModified());
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), "other\n");
    f.close();
    tab->primary->undo();
    window->findChild<QAction *>("file.reload")->trigger();
    QCOMPARE(tab->secondary->textUtf8(), "other\n");
    tab->primary->setCursorPosition(1);
    tab->secondary->setCursorPosition(3);
    QVERIFY(window->close());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window = new Workbench(dir.path());
    tabs = window->findChild<QTabWidget *>();
    QCOMPARE(tabs->count(), 1);
    tab = static_cast<DocumentTab *>(tabs->currentWidget());
    QVERIFY(tab->secondary);
    QCOMPARE(tab->widget(0), static_cast<QWidget *>(tab->secondary));
    QCOMPARE(window->dockWidgetArea(window->findChild<QDockWidget *>("Terminal")),
             Qt::TopDockWidgetArea);
    QCOMPARE(tab->file.path, normalizedPath(path));
    QCOMPARE(tab->primary->cursorPosition(), 1);
    QCOMPARE(tab->secondary->cursorPosition(), 3);
    delete window;
  }

  void openFolderFromEmptySidebarReusesWindow() {
    QTemporaryDir dir;
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    Workbench window(QString{});
    window.show();
    auto *open = window.findChild<QPushButton *>("sidebarOpenFolder");
    QVERIFY(open && open->isVisible());
    QTimer::singleShot(0, &window, [&dir] {
      auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      dialog->setDirectory(dir.path());
      QMetaObject::invokeMethod(dialog, "accept");
    });
    open->click();
    auto *tree = window.findChild<QTreeView *>("workspaceFiles");
    QVERIFY(tree && tree->isVisible());
    auto *model = qobject_cast<QFileSystemModel *>(tree->model());
    QVERIFY(model);
    QCOMPARE(normalizedPath(model->filePath(tree->rootIndex())), normalizedPath(dir.path()));
    QVERIFY(!open->isVisible());
  }

  void closeFolderPromptsAndRestoresSession() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    const QString path = dir.filePath("sample.txt");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("sample\n"), 7);
    file.close();

    Workbench window(dir.path());
    window.show();
    QVERIFY(window.openFile(path));
    auto *tabs = window.findChild<QTabWidget *>();
    auto *tab = static_cast<DocumentTab *>(tabs->currentWidget());
    tab->primary->replaceRange(0, 6, "edited");
    auto *close = window.findChild<QAction *>("workspace.close");
    QVERIFY(close && close->isEnabled());
    QTimer::singleShot(0, &window, [] {
      if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
        box->done(QMessageBox::Cancel);
    });
    close->trigger();
    QCOMPARE(tabs->currentWidget(), tab);
    QVERIFY(tab->primary->isModified());
    tab->primary->undo();
    close->trigger();
    QVERIFY(!close->isEnabled());
    QVERIFY(window.findChild<QPushButton *>("sidebarOpenFolder")->isVisible());
    QCOMPARE(tabs->count(), 1);
    QVERIFY(static_cast<DocumentTab *>(tabs->currentWidget())->file.path.isEmpty());
    QVERIFY(window.switchWorkspace(dir.path()));
    QCOMPARE(static_cast<DocumentTab *>(tabs->currentWidget())->file.path,
             normalizedPath(path));
  }

  void recentFolderSwitchKeepsWindowAndRestoresSessions() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    const auto firstRoot = dir.filePath("first");
    const auto secondRoot = dir.filePath("second");
    QVERIFY(QDir().mkpath(firstRoot));
    QVERIFY(QDir().mkpath(secondRoot));
    const auto firstPath = firstRoot + "/sample.txt";
    const auto secondPath = secondRoot + "/sample.txt";
    for (const auto &path : {firstPath, secondPath}) {
      QFile file(path);
      QVERIFY(file.open(QIODevice::WriteOnly));
      QCOMPARE(file.write("sample\n"), 7);
    }
    {
      Workbench recent(secondRoot);
      recent.setAttribute(Qt::WA_DeleteOnClose, false);
      QVERIFY(recent.openFile(secondPath));
      auto *tabs = recent.findChild<QTabWidget *>();
      auto *tab = static_cast<DocumentTab *>(tabs->currentWidget());
      tab->primary->setCursorPosition(4);
      QVERIFY(recent.close());
    }

    Workbench window(firstRoot);
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.show();
    QVERIFY(window.openFile(firstPath));
    auto *tabs = window.findChild<QTabWidget *>();
    auto *tab = static_cast<DocumentTab *>(tabs->currentWidget());
    tab->primary->replaceRange(0, 6, "edited");
    QTimer::singleShot(0, &window, [] {
      if (auto *box =
              qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
        box->done(QMessageBox::Cancel);
    });
    QVERIFY(!window.switchWorkspace(secondRoot));
    QCOMPARE(tabs->currentWidget(), tab);
    QVERIFY(tab->primary->isModified());
    QCOMPARE(tab->primary->textUtf8(), "edited\n");
    tab->primary->undo();
    QVERIFY(!tab->primary->isModified());
    window.findChild<QAction *>("view.split")->trigger();
    QVERIFY(tab->secondary);
    tab->primary->setCursorPosition(1);
    tab->secondary->setCursorPosition(3);

    auto *recent = window.findChild<QAction *>("workspace.recent");
    QVERIFY(recent);
    QTimer::singleShot(0, &window, [] {
      if (auto *dialog =
              qobject_cast<QInputDialog *>(QApplication::activeModalWidget()))
        dialog->accept();
    });
    recent->trigger();
    QVERIFY(window.isVisible());
    tabs = window.findChild<QTabWidget *>();
    QCOMPARE(tabs->count(), 1);
    tab = static_cast<DocumentTab *>(tabs->currentWidget());
    QCOMPARE(tab->file.path, normalizedPath(secondPath));
    QCOMPARE(tab->primary->cursorPosition(), 4);
    for (auto *widget : QApplication::topLevelWidgets()) {
      if (widget->isVisible() && dynamic_cast<Workbench *>(widget))
        QCOMPARE(widget, &window);
    }

    QVERIFY(window.switchWorkspace(firstRoot));
    tabs = window.findChild<QTabWidget *>();
    QCOMPARE(tabs->count(), 1);
    tab = static_cast<DocumentTab *>(tabs->currentWidget());
    QCOMPARE(tab->file.path, normalizedPath(firstPath));
    QVERIFY(tab->secondary);
    QCOMPARE(tab->primary->cursorPosition(), 1);
    QCOMPARE(tab->secondary->cursorPosition(), 3);
  }

  void quickOpenGoToLineAndFindInFiles() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    const QString root = dir.filePath("repo");
    QVERIFY(QDir().mkpath(root + "/sub"));

    {
      QFile a(root + "/alpha.cpp");
      QVERIFY(a.open(QIODevice::WriteOnly));
      a.write(QStringLiteral("\t// 😀é alpha\r\nint alphabet = 2;\r\n").toUtf8());
    }
    {
      QFile b(root + "/sub/beta.rs");
      QVERIFY(b.open(QIODevice::WriteOnly));
      b.write("fn beta() {\n    let x = 42;\n}\n");
    }

    {
      QFile large(root + "/large.txt");
      QVERIFY(large.open(QIODevice::WriteOnly));
      QVERIFY(large.resize(2 * 1024 * 1024 + 1));
    }

    Workbench window(root);
    window.show();

    auto *quickOpen = window.findChild<QAction *>("workspace.quickOpen");
    QVERIFY(quickOpen);
    QTimer::singleShot(0, &window, [] {
      auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto *query = dialog->findChild<QLineEdit *>();
      QVERIFY(query);
      query->setText("beta");
      dialog->accept();
    });
    quickOpen->trigger();

    auto *tabs = window.findChild<QTabWidget *>();
    QTRY_COMPARE(tabs->count(), 1);
    auto *tab = static_cast<DocumentTab *>(tabs->currentWidget());
    QVERIFY(tab->file.path.endsWith("/sub/beta.rs"));

    auto *gotoLine = window.findChild<QAction *>("edit.gotoLine");
    QVERIFY(gotoLine);
    QTimer::singleShot(0, &window, [] {
      auto *dialog =
          qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      dialog->setTextValue("2:9");
      dialog->accept();
    });
    gotoLine->trigger();
    QCOMPARE(tab->active->cursorLine(), qsizetype{1});
    QCOMPARE(tab->active->cursorColumn(), qsizetype{8});

    auto *findInFiles = window.findChild<QAction *>("workspace.findInFiles");
    QVERIFY(findInFiles);
    findInFiles->trigger();
    auto *dock = window.findChild<QDockWidget *>("Find in Files");
    QVERIFY(dock && dock->isVisible());
    auto *query = dock->findChild<QLineEdit *>("findInFilesQuery");
    auto *results = dock->findChild<QListWidget *>("findInFilesResults");
    QVERIFY(query && results);
    for (auto *box : dock->findChildren<QCheckBox *>()) {
      if (box->text() == "Whole Word")
        box->setChecked(true);
    }
    query->setText("beta");
    QMetaObject::invokeMethod(query, "returnPressed");
    query->setText("alpha");
    QMetaObject::invokeMethod(query, "returnPressed");
    QTRY_COMPARE(results->count(), 1);
    bool reportsPartialResults = false;
    for (const auto *label : dock->findChildren<QLabel *>())
      reportsPartialResults |= label->text().contains("partial results");
    QVERIFY(reportsPartialResults);
    QVERIFY(results->item(0)->text().contains("alpha.cpp:1:"));
    QMetaObject::invokeMethod(results, "itemActivated",
                              Q_ARG(QListWidgetItem *, results->item(0)));
    QTRY_COMPARE(tabs->count(), 2);
    tab = static_cast<DocumentTab *>(tabs->currentWidget());
    QVERIFY(tab->file.path.endsWith("/alpha.cpp"));
    QCOMPARE(tab->active->cursorLine(), qsizetype{0});
    QCOMPARE(tab->active->cursorPosition(),
             QStringLiteral("\t// 😀é ").toUtf8().size());
  }

  void reloadsExternalEditsAndMarksMissingFiles() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    const QString path = dir.filePath("notes.txt");
    const auto write = [&path](const QByteArray &bytes) {
      QFile file(path);
      return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    QVERIFY(write("first\nsecond\n"));
    Workbench window(dir.path());
    window.show();
    QVERIFY(window.openFile(path));
    auto *tabs = window.findChild<QTabWidget *>();
    auto *tab = static_cast<DocumentTab *>(tabs->currentWidget());
    window.findChild<QAction *>("view.split")->trigger();
    QVERIFY(tab->secondary);
    tab->primary->goToLineColumn(1, 2);
    tab->secondary->goToLineColumn(0, 3);

    QVERIFY(write("first changed\nsecond changed\n"));
    QTRY_COMPARE(tab->primary->textUtf8(), QByteArray("first changed\nsecond changed\n"));
    QCOMPARE(tab->secondary->textUtf8(), tab->primary->textUtf8());
    QCOMPARE(tab->primary->cursorLine(), qsizetype{1});
    QCOMPARE(tab->primary->cursorColumn(), qsizetype{2});
    QCOMPARE(tab->secondary->cursorLine(), qsizetype{0});
    QCOMPARE(tab->secondary->cursorColumn(), qsizetype{3});

    QSaveFile replacement(path);
    QVERIFY(replacement.open(QIODevice::WriteOnly));
    QCOMPARE(replacement.write("atomic\n"), 7);
    QVERIFY(replacement.commit());
    QTRY_COMPARE(tab->primary->textUtf8(), QByteArray("atomic\n"));

    tab->primary->replaceRange(0, 6, "unsaved");
    QVERIFY(QFile::remove(path));
    QTRY_VERIFY(tabs->tabText(tabs->currentIndex()).contains("Missing"));
    QCOMPARE(tab->primary->textUtf8(), QByteArray("unsaved\n"));
    QVERIFY(write("restored\n"));
    QTRY_VERIFY(!tabs->tabText(tabs->currentIndex()).contains("Missing"));
    QCOMPARE(tab->primary->textUtf8(), QByteArray("unsaved\n"));
    QVERIFY(tab->primary->isModified());
  }

  void sourceControlRefreshKeepsTheDiffVisible() {
    const QString git = QStandardPaths::findExecutable("git");
    if (git.isEmpty())
      QSKIP("Git is required");
    QTemporaryDir repo;
    QTemporaryDir config;
    QVERIFY(repo.isValid() && config.isValid());
    qputenv("NEBULA_CONFIG_DIR", config.path().toUtf8());
    auto runGit = [&](const QStringList &args) {
      QProcess process;
      process.setWorkingDirectory(repo.path());
      process.start(git, args);
      return process.waitForFinished(5000) && process.exitStatus() == QProcess::NormalExit &&
             process.exitCode() == 0;
    };
    const QString path = repo.filePath("tracked.txt");
    const auto write = [&path](const QByteArray &bytes) {
      QFile file(path);
      return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    QVERIFY(runGit({"init"}));
    QVERIFY(write("original\n"));
    QVERIFY(runGit({"add", "tracked.txt"}));
    QVERIFY(runGit({"-c", "user.name=Nebula Test", "-c", "user.email=test@example.com",
                    "commit", "-m", "initial"}));

    Workbench window(repo.path());
    window.show();
    window.findChild<QAction *>("view.git")->trigger();
    auto *sidebar = window.findChild<QDockWidget *>("WorkspaceSidebar");
    auto *tree = sidebar->findChild<QTreeWidget *>();
    auto *diff = sidebar->findChild<QPlainTextEdit *>();
    QVERIFY(tree && diff);
    const auto labels = sidebar->findChildren<QLabel *>();
    QTRY_VERIFY(std::any_of(labels.cbegin(), labels.cend(), [](const QLabel *label) {
      return label->text() == "Working tree clean.";
    }));
    QCOMPARE(tree->topLevelItemCount(), 2);
    QCOMPARE(tree->topLevelItem(1)->childCount(), 0);
    QVERIFY(write("first change\n"));
    QTRY_COMPARE(tree->topLevelItem(1)->childCount(), 1);
    tree->setCurrentItem(tree->topLevelItem(1)->child(0));
    emit tree->itemActivated(tree->currentItem(), 0);
    QTRY_VERIFY(diff->toPlainText().contains("+first change"));
    QVERIFY(write("second change\n"));
    QTRY_VERIFY(diff->toPlainText().contains("+second change"));
    QCOMPARE(tree->topLevelItem(1)->childCount(), 1);
  }

  void sidebarCreationAndContextMenu() {
    QTemporaryDir dir;
    const QString root = QFileInfo(dir.path()).canonicalFilePath();
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    Workbench window(root);
    window.show();
    QCoreApplication::processEvents();

    auto *newFolder = window.findChild<QToolButton *>("sidebarNewFolder");
    auto *newFile = window.findChild<QToolButton *>("sidebarNewFile");
    auto *tree = window.findChild<QTreeView *>("workspaceFiles");
    QVERIFY(newFolder && newFile && tree);
    auto *model = qobject_cast<QFileSystemModel *>(tree->model());
    QVERIFY(model);

    const auto acceptInput = [&window](const QString &value) {
      QTimer::singleShot(0, &window, [value] {
        auto *dialog =
            qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        dialog->setTextValue(value);
        dialog->accept();
      });
    };

    acceptInput("notes");
    newFolder->click();
    const QString notesDir = root + "/notes";
    QVERIFY(QFileInfo(notesDir).isDir());
    QTRY_VERIFY(model->index(notesDir).isValid());
    tree->setCurrentIndex(model->index(notesDir));

    acceptInput("todo.md");
    newFile->click();
    const QString todoFile = root + "/notes/todo.md";
    QVERIFY(QFileInfo::exists(todoFile));
    auto *tabs = window.findChild<QTabWidget *>();
    QTRY_COMPARE(tabs->count(), 1);
    auto *tab = static_cast<DocumentTab *>(tabs->currentWidget());
    QVERIFY(tab->file.path.endsWith("/notes/todo.md"));

    const QModelIndex notesIndex = model->index(notesDir);
    tree->expand(notesIndex);
    QTRY_VERIFY(model->rowCount(notesIndex) > 0);
    tree->setExpanded(notesIndex, true);
    QTRY_VERIFY(model->index(todoFile).isValid());
    const QModelIndex todoIndex = model->index(todoFile);
    tree->scrollTo(todoIndex);
    QTRY_VERIFY(!tree->visualRect(todoIndex).isEmpty());
    const QPoint itemPos = tree->visualRect(todoIndex).center();

    // Trigger Rename from the context menu and accept the prompt.
    QTimer::singleShot(0, &window, [&] {
      QMenu *menu = nullptr;
      for (auto *w : QApplication::topLevelWidgets()) {
        if (auto *m = qobject_cast<QMenu *>(w); m && m->isVisible()) {
          menu = m;
          break;
        }
      }
      QVERIFY(menu);
      menu->close();
      QStringList labels;
      QAction *rename = nullptr;
      for (auto *action : menu->actions()) {
        if (!action->isSeparator())
          labels << action->text();
        if (action->text() == "Rename…")
          rename = action;
      }
      QVERIFY(labels.contains("Open"));
      QVERIFY(labels.contains("New File…"));
      QVERIFY(labels.contains("New Folder…"));
      QVERIFY(labels.contains("Delete"));
      QVERIFY(labels.contains("Copy Path"));
      QVERIFY(rename);
      acceptInput("renamed.md");
      rename->trigger();
    });
    emit tree->customContextMenuRequested(itemPos);

    const QString renamedFile = root + "/notes/renamed.md";
    QTRY_VERIFY(QFileInfo::exists(renamedFile));
    QVERIFY(!QFileInfo::exists(todoFile));
    QVERIFY(tab->file.path.endsWith("/notes/renamed.md"));

    QTRY_VERIFY(model->index(renamedFile).isValid());
    const QModelIndex renamedIndex = model->index(renamedFile);
    tree->scrollTo(renamedIndex);
    QTRY_VERIFY(!tree->visualRect(renamedIndex).isEmpty());
    QTimer::singleShot(0, &window, [&] {
      QMenu *menu = nullptr;
      for (auto *w : QApplication::topLevelWidgets()) {
        if (auto *m = qobject_cast<QMenu *>(w); m && m->isVisible()) {
          menu = m;
          break;
        }
      }
      QVERIFY(menu);
      menu->close();
      for (auto *action : menu->actions()) {
        if (action->text() == "Copy Path") {
          action->trigger();
          return;
        }
      }
      QFAIL("Copy Path action not found");
    });
    emit tree->customContextMenuRequested(
        tree->visualRect(renamedIndex).center());
    QVERIFY(QApplication::clipboard()->text().endsWith("/notes/renamed.md"));
  }

  void showsDotfilesAndUpdatesInstantly() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QFileInfo(dir.path()).canonicalFilePath();
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());
    QVERIFY(QDir().mkpath(root + "/.hidden"));
    QVERIFY(QDir().mkpath(root + "/.git"));

    auto writeFile = [](const QString &path, const QByteArray &data) {
      QFile file(path);
      if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
      return file.write(data) == data.size();
    };
    QVERIFY(writeFile(root + "/.env", "DOTENV_SECRET=1\n"));
    QVERIFY(writeFile(root + "/.hidden/secret.txt", "top secret\n"));
    QVERIFY(writeFile(root + "/.git/config", "[core]\n"));
    const QString notesPath = root + "/notes.txt";
    QVERIFY(writeFile(notesPath, "line one\nline two\n"));

    Workbench window(root);
    window.show();
    QCoreApplication::processEvents();

    auto *tree = window.findChild<QTreeView *>("workspaceFiles");
    QVERIFY(tree);
    auto *model = qobject_cast<QFileSystemModel *>(tree->model());
    QVERIFY(model);

    // Dotfiles and dotfolders appear in Explorer.
    QTRY_VERIFY(model->index(root + "/.env").isValid());
    QTRY_VERIFY(model->index(root + "/.hidden").isValid());
    tree->expand(model->index(root + "/.hidden"));
    QTRY_VERIFY(model->index(root + "/.hidden/secret.txt").isValid());

    // Externally created dotfiles and dotfolders appear automatically.
    QVERIFY(QDir().mkpath(root + "/.newdir"));
    QVERIFY(writeFile(root + "/.newdot", "hello\n"));
    QTRY_VERIFY(model->index(root + "/.newdir").isValid());
    QTRY_VERIFY(model->index(root + "/.newdot").isValid());

    // Open file updates automatically on external write and atomic save.
    QVERIFY(window.openFile(notesPath));
    auto *tabs = window.findChild<QTabWidget *>();
    QTRY_COMPARE(tabs->count(), 1);
    auto *tab = static_cast<DocumentTab *>(tabs->currentWidget());
    tab->primary->goToLineColumn(1, 3);

    QVERIFY(writeFile(notesPath, "line one\nline updated\n"));
    QTRY_COMPARE(tab->primary->textUtf8(),
                 QByteArray("line one\nline updated\n"));
    QVERIFY(!tab->primary->isModified());
    QCOMPARE(tab->primary->cursorLine(), qsizetype{1});
    QCOMPARE(tab->primary->cursorColumn(), qsizetype{3});

    QSaveFile atomicOut(notesPath);
    QVERIFY(atomicOut.open(QIODevice::WriteOnly));
    QCOMPARE(atomicOut.write("line one\natomic updated\n"), 24);
    QVERIFY(atomicOut.commit());
    QTRY_COMPARE(tab->primary->textUtf8(),
                 QByteArray("line one\natomic updated\n"));
    QVERIFY(!tab->primary->isModified());

    // Unsaved local edits are preserved when disk changes.
    tab->primary->replaceRange(0, 4, "edited");
    QVERIFY(tab->primary->isModified());
    QVERIFY(writeFile(notesPath, "external overwrite\n"));
    QTRY_VERIFY(window.statusBar()->currentMessage().contains("changed on disk"));
    QVERIFY(tab->primary->textUtf8().startsWith("edited"));

    // Deletion is reported while preserving the in-memory buffer.
    QVERIFY(QFile::remove(notesPath));
    QTRY_VERIFY(window.statusBar()->currentMessage().contains("removed from disk"));
    QVERIFY(tab->primary->textUtf8().startsWith("edited"));

    // Quick Open finds files in dotfolders and excludes .git internals.
    auto *quickOpen = window.findChild<QAction *>("workspace.quickOpen");
    QVERIFY(quickOpen);
    QStringList gitMatches;
    QTimer::singleShot(0, &window, [&] {
      auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto *query = dialog->findChild<QLineEdit *>();
      auto *list = dialog->findChild<QListWidget *>();
      QVERIFY(query && list);
      query->setText(".git/config");
      for (int i = 0; i < list->count(); ++i)
        gitMatches << list->item(i)->text();
      query->setText("secret.txt");
      dialog->accept();
    });
    quickOpen->trigger();
    QVERIFY(gitMatches.isEmpty());
    QTRY_COMPARE(tabs->count(), 2);
    tab = static_cast<DocumentTab *>(tabs->currentWidget());
    QVERIFY(tab->file.path.endsWith("/.hidden/secret.txt"));

    // Find in Files searches inside dotfiles too.
    window.findChild<QAction *>("workspace.findInFiles")->trigger();
    auto *dock = window.findChild<QDockWidget *>("Find in Files");
    QVERIFY(dock);
    auto *query = dock->findChild<QLineEdit *>("findInFilesQuery");
    auto *results = dock->findChild<QListWidget *>("findInFilesResults");
    QVERIFY(query && results);
    query->setText("DOTENV_SECRET");
    QMetaObject::invokeMethod(query, "returnPressed");
    QTRY_COMPARE(results->count(), 1);
    QVERIFY(results->item(0)->text().contains(".env:1:"));
  }

  void sourceControlRefreshesOnFileChanges() {
    const QString git = QStandardPaths::findExecutable("git");
    if (git.isEmpty())
      QSKIP("Git is required for Source Control auto-refresh test.");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QFileInfo(dir.path()).canonicalFilePath();
    qputenv("NEBULA_CONFIG_DIR", dir.filePath("config").toUtf8());

    auto runGit = [&](const QStringList &args) {
      QProcess process;
      process.setWorkingDirectory(root);
      process.start(git, args);
      if (!process.waitForFinished(5000))
        return false;
      return process.exitStatus() == QProcess::NormalExit &&
             process.exitCode() == 0;
    };
    QVERIFY(runGit({"init"}));
    QVERIFY(runGit({"config", "user.name", "Nebula Test"}));
    QVERIFY(runGit({"config", "user.email", "test@example.com"}));

    QFile initial(root + "/initial.txt");
    QVERIFY(initial.open(QIODevice::WriteOnly));
    QCOMPARE(initial.write("v1\n"), 3);
    initial.close();
    QVERIFY(runGit({"add", "initial.txt"}));
    QVERIFY(runGit({"commit", "-m", "init"}));

    Workbench window(root);
    window.show();
    window.findChild<QAction *>("view.git")->trigger();
    auto *sidebar = window.findChild<QDockWidget *>("WorkspaceSidebar");
    auto *gitTree = sidebar->findChild<QTreeWidget *>();
    QVERIFY(gitTree);
    QTRY_VERIFY(gitTree->isVisible());
    QCOMPARE(gitTree->topLevelItemCount(), 2);
    QCOMPARE(gitTree->topLevelItem(0)->childCount(), 0);
    QCOMPARE(gitTree->topLevelItem(1)->childCount(), 0);

    QFile added(root + "/added.txt");
    QVERIFY(added.open(QIODevice::WriteOnly));
    QCOMPARE(added.write("new\n"), 4);
    added.close();
    QFile dotenv(root + "/.env");
    QVERIFY(dotenv.open(QIODevice::WriteOnly));
    QCOMPARE(dotenv.write("KEY=1\n"), 6);
    dotenv.close();

    QTRY_COMPARE(gitTree->topLevelItem(1)->childCount(), 2);
  }
};
QTEST_MAIN(WorkbenchTest)
#include "WorkbenchTest.moc"
