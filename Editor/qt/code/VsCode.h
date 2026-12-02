#pragma once
#include <QString>
#include <filesystem>
namespace e999::vscode {
// Scripts are edited in VS Code (the built-in code editor was removed in 1.3). These helpers find VS Code,
// open a project folder / file:line in it and install the Engine999 extension (completion, hover, debugger).
// Code.exe: E999_VSCODE, the per-user install, Program Files, then `code` on PATH. Empty when not installed.
std::filesystem::path FindExe();
// Opens the project folder (reusing its window) and, when given, the file at a 1-based line.
// Throws when VS Code is not installed.
void Open(const std::filesystem::path& folder,const std::filesystem::path& file={},int line=0);
// Command-line arguments for Open (tests check them without starting VS Code).
QStringList OpenArguments(const std::filesystem::path& folder,const std::filesystem::path& file,int line);
// Bundled extension: <bin>/Tools/vscode/engine999.vsix. Installed() compares the stamp written by Install().
std::filesystem::path Extension(const std::filesystem::path& bin);
bool Installed(const std::filesystem::path& vsix);
// Runs `code --install-extension <vsix> --force` (blocking, up to 60 s); returns the CLI output, throws on failure.
QString Install(const std::filesystem::path& vsix);
// %LOCALAPPDATA%\Engine999\editors\<pid>.json: how the VS Code extension finds this editor
// (debug port, project folder, Assets/Studio for completion). Removed when the editor closes.
std::filesystem::path BridgeFile();
void WriteBridge(int port,const std::filesystem::path& bin,const std::filesystem::path& project);
void RemoveBridge();
}
