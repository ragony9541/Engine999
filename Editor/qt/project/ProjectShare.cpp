#include "ProjectShare.h"
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <windows.h>
#include <algorithm>
#include <stdexcept>
namespace e999::share {
namespace {
constexpr std::uintmax_t GitHubFileLimit=100ull*1024*1024;
QString Text(const std::filesystem::path& path){return QString::fromStdWString(path.wstring());}
struct Output {int code=-1;QString text;};
// ext:: URLs run commands; a pasted address must never be able to do that.
Output Try(const std::filesystem::path& folder,const QStringList& arguments){
 const auto git=FindGit();if(git.isEmpty())throw std::runtime_error("Git is not installed. Install Git for Windows (git-scm.com) to share projects.");
 QProcess process;process.setProgram(git);process.setArguments(QStringList{"-c","core.quotepath=off","-c","protocol.ext.allow=never","--literal-pathspecs"}+arguments);if(!folder.empty())process.setWorkingDirectory(Text(folder));
 auto environment=QProcessEnvironment::systemEnvironment();environment.insert("GIT_TERMINAL_PROMPT","0");process.setProcessEnvironment(environment);process.setProcessChannelMode(QProcess::MergedChannels);
 process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a){a->flags|=CREATE_NO_WINDOW;});
 process.start();if(!process.waitForStarted())throw std::runtime_error("Cannot start Git.");process.closeWriteChannel();
 if(!process.waitForFinished(60*60*1000)){process.kill();process.waitForFinished();throw std::runtime_error("Git did not finish within an hour.");}
 return {process.exitStatus()==QProcess::NormalExit?process.exitCode():-1,QString::fromUtf8(process.readAll()).trimmed()};}
QString Run(const std::filesystem::path& folder,const QStringList& arguments){auto result=Try(folder,arguments);if(result.code)throw std::runtime_error(("git "+arguments.first()+" failed:\n"+result.text).toStdString());return result.text;}
QString Config(const std::filesystem::path& root,const QString& key){return Try(root,{"config",key}).text;}
bool OwnRepository(const std::filesystem::path& root){std::error_code e;return std::filesystem::exists(root/".git",e);}
void WriteNew(const std::filesystem::path& file,const QByteArray& bytes){if(std::filesystem::exists(file))return;QFile out(Text(file));if(!out.open(QIODevice::WriteOnly)||out.write(bytes)!=bytes.size())throw std::runtime_error("Cannot write "+file.filename().string()+".");}
void SetAuthor(const std::filesystem::path& root,const QString& author){if(author.isEmpty())return;if(Config(root,"user.name").isEmpty())Run(root,{"config","--local","user.name",author});if(Config(root,"user.email").isEmpty())Run(root,{"config","--local","user.email","engine999-user@users.noreply.invalid"});}
bool Commit(const std::filesystem::path& root,const QString& message){Run(root,{"add","-A"});if(Run(root,{"status","--porcelain"}).isEmpty())return false;Run(root,{"commit","-m",message.trimmed().isEmpty()?QString("Engine999 sync"):message.trimmed()});return true;}
QStringList Zero(const QString& text){return text.split(QChar(0),Qt::SkipEmptyParts);}
QStringList Unmerged(const std::filesystem::path& root){return Zero(Run(root,{"diff","--name-only","--diff-filter=U","-z"}));}
bool Merging(const std::filesystem::path& root){return Try(root,{"rev-parse","-q","--verify","MERGE_HEAD"}).code==0;}
QString Head(const std::filesystem::path& root){auto head=Try(root,{"rev-parse","-q","--verify","HEAD"});return head.code?QString{}:head.text;}
QStringList Large(const std::filesystem::path& root){QFile attributes(Text(root/".gitattributes"));if(attributes.open(QIODevice::ReadOnly)&&attributes.readAll().contains("filter=lfs"))return {};QStringList found;for(const auto& name:Zero(Run(root,{"ls-files","-z"}))){std::error_code e;const auto size=std::filesystem::file_size(root/name.toStdWString(),e);if(!e&&size>GitHubFileLimit)found<<name;}return found;}
void Push(const std::filesystem::path& root){Run(root,{"push","-u","origin","HEAD"});}
constexpr char Ignore[]="# Written by Engine999 when the project was shared.\n.editor/\n.vs/\n.vscode/\n.idea/\nThumbs.db\nDesktop.ini\n*.log\n*.tmp\n*.exe\n";
// Bytes stay exact on every machine. A project file conflicts as a whole: text markers would break it.
constexpr char Attributes[]="# Written by Engine999 when the project was shared.\n* -text\n*.e999project -merge\n*.glb binary\n*.e999 binary\n*.e999curves binary\n*.png binary\n*.jpg binary\n*.jpeg binary\n*.bmp binary\n*.dds binary\n*.wav binary\n*.ogg binary\n*.mp3 binary\n";
}
QString FindGit(){
 auto found=QStandardPaths::findExecutable("git");if(!found.isEmpty())return found;
 QStringList bases;for(const char* name:{"ProgramW6432","ProgramFiles","LOCALAPPDATA"}){const auto base=qEnvironmentVariable(name);if(!base.isEmpty())bases<<base;}
 for(const auto& base:bases)for(const auto& candidate:{base+"/Git/cmd/git.exe",base+"/Programs/Git/cmd/git.exe"})if(QFile::exists(candidate))return candidate;
 for(const auto& base:bases){QDir studio(base+"/Microsoft Visual Studio");for(const auto& version:studio.entryList(QDir::Dirs|QDir::NoDotAndDotDot))for(const auto& edition:QDir(studio.filePath(version)).entryList(QDir::Dirs|QDir::NoDotAndDotDot)){const auto candidate=studio.filePath(version+"/"+edition+"/Common7/IDE/CommonExtensions/Microsoft/TeamFoundation/Team Explorer/Git/cmd/git.exe");if(QFile::exists(candidate))return candidate;}}
 return {};}
bool NeedsAuthor(const std::filesystem::path& root){return Config(root,"user.name").isEmpty()||Config(root,"user.email").isEmpty();}
QString Remote(const std::filesystem::path& root){if(!OwnRepository(root))return {};auto remote=Try(root,{"remote","get-url","origin"});return remote.code?QString{}:remote.text;}
void CheckUrl(const QString& url){
 if(url.isEmpty()||url!=url.trimmed()||url.startsWith('-')||url.contains(QRegularExpression(R"([\x00-\x1f])")))throw std::runtime_error("Enter the repository address.");
 if(url.contains("::"))throw std::runtime_error("This kind of repository address is not allowed.");
 if(url.contains(QRegularExpression(R"(://[^/@]*:[^/@]*@)")))throw std::runtime_error("Do not put a password or token in the address: it would be stored in the project. Git asks you to sign in instead.");}
void Start(const std::filesystem::path& root,const QString& url,const QString& author){
 CheckUrl(url);const auto current=Remote(root);if(!current.isEmpty()&&current!=url)throw std::runtime_error("This project is already shared with "+current.toStdString()+".");
 if(!OwnRepository(root))Run(root,{"init","-b","main"});
 if(Merging(root))throw std::runtime_error("This project is in the middle of a Git merge.");
 WriteNew(root/".gitignore",Ignore);WriteNew(root/".gitattributes",Attributes);SetAuthor(root,author);
 if(current.isEmpty())Run(root,{"remote","add","origin",url});
 Commit(root,"Share project");Push(root);}
std::filesystem::path Clone(const QString& url,const std::filesystem::path& folder){
 CheckUrl(url);std::error_code e;if(std::filesystem::exists(folder,e)&&!std::filesystem::is_empty(folder,e))throw std::runtime_error("Choose a new or empty folder so existing files are preserved.");
 std::filesystem::create_directories(folder.parent_path());Run(folder.parent_path(),{"clone","--",url,Text(folder)});
 std::vector<std::filesystem::path> projects;for(auto& entry:std::filesystem::directory_iterator(folder))if(entry.is_regular_file()&&entry.path().extension()==L".e999project")projects.push_back(entry.path());
 for(const auto& project:projects)if(project.stem()==folder.filename())return project;return projects.size()==1?projects.front():std::filesystem::path{};}
QString RepositoryName(const QString& url){auto name=url.trimmed();while(name.endsWith('/')||name.endsWith('\\'))name.chop(1);if(name.endsWith(".git",Qt::CaseInsensitive))name.chop(4);return name.mid(name.lastIndexOf(QRegularExpression(R"([/\\:])"))+1);}
SyncResult Sync(const std::filesystem::path& root,const QString& message,const QString& author){
 SyncResult result;if(Remote(root).isEmpty())throw std::runtime_error("This project is not shared yet.");
 // A merge left open by an earlier run: "add -A" would commit its conflicts as resolved.
 if(Merging(root)){result.conflicts=Unmerged(root);if(!result.conflicts.isEmpty())return result;}
 SetAuthor(root,author);Commit(root,message);Run(root,{"fetch","origin"});
 const auto branch=Run(root,{"rev-parse","--abbrev-ref","HEAD"});const auto upstream="origin/"+branch;
 if(Try(root,{"rev-parse","-q","--verify",upstream}).code==0){const auto before=Head(root);
  auto merge=Try(root,{"merge","--no-edit",upstream});
  if(merge.code){result.conflicts=Unmerged(root);if(result.conflicts.isEmpty())throw std::runtime_error(("git merge failed:\n"+merge.text).toStdString());return result;}
  result.changed=Head(root)!=before;}
 result.large=Large(root);Push(root);return result;}
SyncResult Resolve(const std::filesystem::path& root,const QMap<QString,bool>& keepMine){
 for(const auto& file:Unmerged(root)){if(!keepMine.contains(file))throw std::runtime_error("Choose a version of "+file.toStdString()+".");
  const bool mine=keepMine.value(file);const auto stages=Run(root,{"ls-files","-u","--",file});
  // The chosen side deleted this file: resolving to that side deletes it here too.
  if(stages.contains(mine?" 2\t":" 3\t")){Run(root,{"checkout",mine?"--ours":"--theirs","--",file});Run(root,{"add","--",file});}else Run(root,{"rm","-f","--",file});}
 Run(root,{"commit","--no-edit"});SyncResult result;result.changed=true;result.large=Large(root);Push(root);return result;}
void Abort(const std::filesystem::path& root){if(Merging(root))Run(root,{"merge","--abort"});}
}
