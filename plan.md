# Nebula Code v1

## Goal and development baseline

Build a lightweight, offline-first native editor for Intel macOS, with a compact workbench, customizable themes, and CPU-rendered editing. The first usable milestone prioritizes daily editing and an interactive terminal. The first public release adds C/C++ language intelligence and local Git workflows. Linux and Windows follow after v1. AI integration is outside project scope.

The reference machine reports macOS 15.8.3 on x86_64, a four-core Intel Core i5 at 1.8 GHz, 12 GB RAM, and Intel UHD 620 graphics. It has Apple Clang 17, the macOS 15.5 SDK, Qt Widgets 6.12, CMake 4.5, Ninja, Git, and Apple clangd. The active developer directory is Command Line Tools. The first milestone will verify building and packaging with that setup. Full Xcode is the fallback if validation fails. [Qt macOS requirements](https://doc.qt.io/qt-6/macos.html)

## Architecture and technology

- **Build and shell.** Use C++20 with C dependencies, CMake presets, Ninja, CTest, and Qt Test. Use Qt Widgets for a shared cross-platform shell with CPU-painted editor and minimap, a distinct Nebula visual style, and built-in light and dark themes. Use versioned local JSON for themes and keyboard overrides. Route menus, shortcuts, and the command palette through one command registry with stable IDs and context-aware bindings.
- **Editor and workspace.** Use upstream Scintilla’s Qt port and Lexilla. Scintilla owns the text buffer and undo history. Split views share that document and maintain independent view state. Render the minimap as a bounded, cached summary of lines and syntax colors. Use one folder per window, lazy explorer loading, and local session restore for recent folders, tabs, and splits. Support UTF-8, preserve BOM and line endings for supported files, save atomically, and surface external changes before overwriting edits. Tree-sitter can be reconsidered when a concrete feature needs it. [Scintilla documentation](https://scintilla.org/ScintillaDoc.html) · [Lexilla](https://www.scintilla.org/Lexilla.html)
- **Terminal.** Embed QTermWidget behind a `TerminalSession` interface. Start the configured shell on a real PTY in the workspace root, cap scrollback, handle resize and job control, and clean up sessions when closed. Validate QTermWidget’s Intel macOS build and runtime early. If it fails the terminal gate after testing with the supported toolchain, bring that evidence back before switching to libvterm with a custom Qt view and PTY adapter. Linux can reuse the POSIX approach. The Windows port will evaluate ConPTY and its frontend separately. [QTermWidget](https://github.com/lxqt/qtermwidget)
- **Developer services.** Run clangd lazily as a local subprocess, configured by the user or discovered on the machine. Use LSP 3.17 JSON-RPC over stdio, one server per workspace, negotiated position encoding, and versioned document synchronization. Provide completion, diagnostics, go-to-definition, and find references. Use asynchronous Git CLI calls with argument vectors for status, diff, stage, unstage, and commit. Serialize Git writes per repository and refresh after each operation. Show subprocess errors in the UI, and keep editing usable when either tool is missing or fails. [LSP specification](https://microsoft.github.io/language-server-protocol/) · [clangd setup](https://clangd.llvm.org/installation.html)
- **Project structure and distribution.** Use `src/app/` for composition, `src/{editor,workspace,terminal,lsp,git}/` for feature modules, and `src/platform/` for OS adapters. Keep tests and fixtures in `tests/`, built-in themes in `resources/`, and dependency pins and bundle configuration in `cmake/`. Publish under GPLv3. Bundle Qt, Scintilla, Lexilla, and QTermWidget in the Intel Mac app and publish corresponding source, notices, and build instructions. Git and clangd are optional local tools. Core editing and terminal use require no network, Electron, Chromium, Node.js, or GPU acceleration. [Qt licensing](https://doc.qt.io/qt-6/licensing.html) · [Qt deployment](https://doc.qt.io/qt-6/macos-deployment.html)

## Milestones and acceptance criteria

| Milestone | Implementation checklist and exit criteria |
|---|---|
| **0. Prove the stack** | Build and launch a Release x86_64 bundle with Qt Widgets, Scintilla/Lexilla, and QTermWidget. Prove syntax coloring, shared split buffers, multiple selections, and interactive `vim` and `top`. Validate that the bundle launches with build-tool paths removed and the UI works with CPU painting. Record the working toolchain, dependency revisions, and baseline measurements. |
| **1. Daily editing** | Deliver explorer, tabs, splits, minimap, highlighting, folding, multiple cursors, find/replace, themes, palette, shortcuts, session restore, and a terminal panel. Reopen a workspace with its tab and split layout intact. Verify multi-cursor edits undo together, split views stay synchronized, save failures preserve edits, and the terminal supports resize, Unicode, paste, Ctrl-C, and foreground/background jobs. |
| **2. Code intelligence and Git** | Use a CMake fixture with `compile_commands.json` to verify completion, diagnostics, definitions, and references across files. Verify position mapping around multibyte text, stale response handling, and server restart. Exercise status, staged and unstaged diffs, stage, unstage, and commit offline in a fixture repository with renamed and untracked files. Branch and remote operations remain available through the terminal. |
| **3. Public Intel macOS release** | Run the automated suite and manual acceptance checks, pass the performance gates, and publish the x86_64 app with source and dependency notices. Verify the packaged build from a clean location with networking disabled and Homebrew paths removed. Document optional Git and clangd setup and the supported installation procedure. |

## Testing and performance

Use unit tests for command bindings, settings parsing, document position conversion, and LSP framing. Use integration tests for shared-buffer edits, file save and reload behavior, session restore, a fake LSP subprocess, a real clangd fixture, and a temporary Git repository. Run the terminal and visual acceptance pass on the Hackintosh, covering IME input, HiDPI, keyboard focus, theme contrast, prompt behavior, and full-screen CLI applications.

Proposed Release-build gates on the reference Mac:

| Metric | Target |
|---|---:|
| Cold launch to a usable empty editor, median of five runs | ≤ 1.5 s |
| Idle app memory, empty workspace | ≤ 100 MiB RSS |
| Idle app memory, 10 source tabs and one idle terminal | ≤ 160 MiB RSS |
| Idle app CPU, 60-second average with the foreground window settled | < 1% of one logical core |
| Open a 1 MiB C++ fixture to an editable view, median of five runs | ≤ 500 ms |
| Key event to painted update during typing in that fixture, p95 | ≤ 32 ms |

Record measurements against fixed fixtures with the toolchain, screen scale, and background process state documented. Report editor RSS and CPU separately from shell, Git, and language-server processes. Use a large-file fixture to verify the app stays responsive with expensive features reduced.

## Approval and handoff

Implementation begins only after explicit approval of this plan.
