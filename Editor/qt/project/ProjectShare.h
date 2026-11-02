#pragma once
// Whole-project sharing between teammates through a Git remote (GitHub, GitLab, a shared bare repository).
// Runs the git command line and has no UI, so it can run off the UI thread. Every call throws
// std::runtime_error with git's message on failure. Sign-in is left to git's credential manager.
#include <QMap>
#include <QString>
#include <QStringList>
#include <filesystem>
namespace e999::share {
// git.exe from PATH, Git for Windows or Visual Studio; empty when none is installed.
QString FindGit();
// True when git has no user.name yet, so the caller must ask for a name to pass as `author`.
bool NeedsAuthor(const std::filesystem::path& root);
// The origin URL of the project folder's own repository; empty when the project is not shared.
QString Remote(const std::filesystem::path& root);
// Rejects URLs that would store a password in the project or are not plain repository addresses.
void CheckUrl(const QString& url);
// Makes the folder a repository (existing .gitignore / .gitattributes are kept), commits and pushes it.
void Start(const std::filesystem::path& root,const QString& url,const QString& author);
// Clones into `folder` (new or empty). Returns the project file, empty when several need a choice.
std::filesystem::path Clone(const QString& url,const std::filesystem::path& folder);
QString RepositoryName(const QString& url);
struct SyncResult {
 bool changed=false;     // Files on disk changed: the project must be reloaded.
 QStringList conflicts;  // Non-empty: stopped mid-merge, nothing pushed. Call Resolve or Abort.
 QStringList large;      // Files over 100 MiB without Git LFS, which GitHub refuses.
};
// Commits local files, merges the remote and pushes.
SyncResult Sync(const std::filesystem::path& root,const QString& message,const QString& author);
// Finishes a stopped merge: each conflicted file maps to true (keep mine) or false (take theirs), then pushes.
SyncResult Resolve(const std::filesystem::path& root,const QMap<QString,bool>& keepMine);
// Leaves the merge; the local commit stays and the next Sync tries again.
void Abort(const std::filesystem::path& root);
}
