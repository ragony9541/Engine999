#include "VsCode.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <Windows.h>
#include <stdexcept>
namespace e999::vscode {
namespace {
QString Text(const std::filesystem::path& path){return QString::fromStdWString(path.wstring());}
std::filesystem::path Env(const wchar_t* name){wchar_t value[32768]{};const auto size=GetEnvironmentVariableW(name,value,32768);return size&&size<32768?std::filesystem::path(value):std::filesystem::path{};}
bool File(const std::filesystem::path& path){std::error_code error;return !path.empty()&&std::filesystem::is_regular_file(path,error);}
// cli.js sits under resources/app/out, inside a versioned folder in current releases (Code.exe/<hash>/resources/...).
std::filesystem::path Cli(const std::filesystem::path& exe){
 const auto root=exe.parent_path();if(File(root/"resources/app/out/cli.js"))return root/"resources/app/out/cli.js";
 std::filesystem::path best;std::filesystem::file_time_type newest{};std::error_code error;
 for(auto& entry:std::filesystem::directory_iterator(root,error)){auto cli=entry.path()/"resources/app/out/cli.js";if(entry.is_directory(error)&&File(cli)){auto time=std::filesystem::last_write_time(cli,error);if(best.empty()||time>newest){best=cli;newest=time;}}}
 return best;}
QString Stamp(const std::filesystem::path& vsix){QFileInfo info(Text(vsix));return QString::number(info.size())+":"+QString::number(info.lastModified().toMSecsSinceEpoch());}
bool ExtensionFolder(){QDir folder(Text(Env(L"USERPROFILE")/".vscode/extensions"));return !folder.entryList({"ragony.engine999-*"},QDir::Dirs|QDir::NoDotAndDotDot).isEmpty();}
}
std::filesystem::path FindExe(){
 if(auto custom=Env(L"E999_VSCODE");File(custom))return custom;
 for(auto base:{Env(L"LOCALAPPDATA")/"Programs",Env(L"ProgramFiles"),Env(L"ProgramFiles(x86)")})if(!base.empty()&&File(base/"Microsoft VS Code/Code.exe"))return base/"Microsoft VS Code/Code.exe";
 // `code` on PATH is <install>/bin/code.cmd.
 wchar_t found[MAX_PATH]{};if(SearchPathW(nullptr,L"code.cmd",nullptr,MAX_PATH,found,nullptr)){auto exe=std::filesystem::path(found).parent_path().parent_path()/"Code.exe";if(File(exe))return exe;}
 return {};}
QStringList OpenArguments(const std::filesystem::path& folder,const std::filesystem::path& file,int line){
 QStringList arguments{QDir::toNativeSeparators(Text(folder))};
 if(!file.empty())arguments<<"-g"<<QDir::toNativeSeparators(Text(file))+(line>0?":"+QString::number(line):QString{});
 return arguments;}
void Open(const std::filesystem::path& folder,const std::filesystem::path& file,int line){
 const auto exe=FindExe();if(exe.empty())throw std::runtime_error("VS Code was not found. Install it from code.visualstudio.com (or set E999_VSCODE to Code.exe).");
 QProcess process;auto environment=QProcessEnvironment::systemEnvironment();environment.remove("ELECTRON_RUN_AS_NODE");process.setProcessEnvironment(environment);
 process.setProgram(Text(exe));process.setArguments(OpenArguments(folder,file,line));
 if(!process.startDetached())throw std::runtime_error("Cannot start VS Code: "+process.errorString().toStdString());}
std::filesystem::path Extension(const std::filesystem::path& bin){return bin/"Tools/vscode/engine999.vsix";}
bool Installed(const std::filesystem::path& vsix){QSettings settings;return ExtensionFolder()&&settings.value("vscode/extension").toString()==Stamp(vsix);}
QString Install(const std::filesystem::path& vsix){
 if(!File(vsix))throw std::runtime_error("The Engine999 VS Code extension is missing: "+vsix.u8string());
 const auto exe=FindExe();if(exe.empty())throw std::runtime_error("VS Code was not found. Install it from code.visualstudio.com (or set E999_VSCODE to Code.exe).");
 const auto cli=Cli(exe);if(cli.empty())throw std::runtime_error("VS Code command line (cli.js) was not found next to "+exe.u8string());
 QProcess process;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("ELECTRON_RUN_AS_NODE","1");environment.remove("VSCODE_DEV");process.setProcessEnvironment(environment);process.setProcessChannelMode(QProcess::MergedChannels);
 process.start(Text(exe),{Text(cli),"--install-extension",QDir::toNativeSeparators(Text(vsix)),"--force"});
 if(!process.waitForStarted(10000))throw std::runtime_error("Cannot start VS Code to install the extension.");
 if(!process.waitForFinished(60000)){process.kill();throw std::runtime_error("Installing the VS Code extension timed out.");}
 const auto output=QString::fromUtf8(process.readAll()).trimmed();
 if(process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0)throw std::runtime_error("Installing the VS Code extension failed: "+output.toStdString());
 QSettings settings;settings.setValue("vscode/extension",Stamp(vsix));return output;}
std::filesystem::path BridgeFile(){return Env(L"LOCALAPPDATA")/"Engine999/editors"/(std::to_wstring(GetCurrentProcessId())+L".json");}
void WriteBridge(int port,const std::filesystem::path& bin,const std::filesystem::path& project){
 const auto file=BridgeFile();QDir().mkpath(Text(file.parent_path()));
 QJsonObject json{{"pid",qint64(GetCurrentProcessId())},{"port",port},{"version",QCoreApplication::applicationVersion()},{"bin",Text(bin)},{"studio",Text(bin/"Assets/Studio")},{"guide",Text(bin/"Docs/ScriptGuide.md")},{"project",Text(project)}};
 const auto bytes=QJsonDocument(json).toJson(QJsonDocument::Indented);
 QFile current(Text(file));if(current.open(QIODevice::ReadOnly)&&current.readAll()==bytes)return;current.close();
 QSaveFile output(Text(file));if(output.open(QIODevice::WriteOnly)&&output.write(bytes)==bytes.size())output.commit();}
void RemoveBridge(){std::error_code error;std::filesystem::remove(BridgeFile(),error);}
}
