// Project sharing against a real local bare repository: share, clone, automatic merge, conflicts
// (mine / theirs / deleted / abort), kept user files and refused addresses.
#include "Editor/qt/project/ProjectShare.h"
#include "Engine/authoring/ProjectDocument.h"
#include <QCoreApplication>
#include <QProcess>
#include <windows.h>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
namespace fs=std::filesystem;namespace share=e999::share;
static void Check(bool ok,const std::string& text){if(!ok)throw std::runtime_error(text);}
static void Write(const fs::path& file,const std::string& text){fs::create_directories(file.parent_path());std::ofstream(file,std::ios::binary)<<text;}
static std::string Read(const fs::path& file){std::ifstream in(file,std::ios::binary);std::ostringstream out;out<<in.rdbuf();return out.str();}
static bool Refused(const QString& url){try{share::CheckUrl(url);return false;}catch(const std::runtime_error&){return true;}}
int main(int argc,char** argv){QCoreApplication app(argc,argv);try{
 const auto git=share::FindGit();if(git.isEmpty()){std::cout<<"Project share: Git is not installed, skipped.\n";return 0;}
 const auto root=fs::temp_directory_path()/(L"E999ProjectShare-"+std::to_wstring(GetCurrentProcessId()));fs::remove_all(root);
 struct Cleanup{fs::path path;~Cleanup(){std::error_code e;for(auto& entry:fs::recursive_directory_iterator(path,fs::directory_options::skip_permission_denied,e))fs::permissions(entry.path(),fs::perms::owner_all,fs::perm_options::add,e);fs::remove_all(path,e);}} cleanup{root};
 const auto remote=root/L"공유 저장소.git";fs::create_directories(remote);QProcess bare;bare.start(git,{"init","--bare","-b","main",QString::fromStdWString(remote.wstring())});Check(bare.waitForFinished(30000)&&bare.exitCode()==0,"Cannot create the test remote.");
 const auto url=QString::fromStdWString(remote.wstring());
 for(const auto& bad:{QString("ext::sh -c calc"),QString("--upload-pack=calc"),QString("https://me:secret@example.com/a.git"),QString("")})Check(Refused(bad),"Unsafe address accepted: "+bad.toStdString());
 Check(!Refused("https://github.com/team/game.git")&&!Refused("git@github.com:team/game.git")&&!Refused(url),"Valid address refused.");
 Check(share::RepositoryName("https://github.com/team/game.git/")=="game"&&share::RepositoryName("git@github.com:game.git")=="game","Repository name.");

 // A shares a project with a script, a binary asset and a user's own .gitignore.
 const auto a=root/L"철수"/L"게임";e999::ProjectDocument document;document.Starter();document.Save(a/L"게임.e999project");
 Write(a/"Scripts/Shared.rb","one\ntwo\nthree\n");Write(a/"Assets/Model.glb",std::string("glTF\0\r\n\x01",8));Write(a/".gitignore","Private/\n");Write(a/"Private/secret.txt","local only");
 Check(share::Remote(a).isEmpty(),"Unshared project has a remote.");share::Start(a,url,"Author A");Check(share::Remote(a)==url,"Remote not recorded.");
 Check(Read(a/".gitignore")=="Private/\n","An existing .gitignore was overwritten.");
 bool other=false;try{share::Start(a,"https://example.com/other.git","Author A");}catch(const std::runtime_error&){other=true;}Check(other,"Project moved to a second remote.");

 // B receives the whole project: it loads, bytes are exact, ignored files stayed behind.
 const auto b=root/L"영희"/L"게임";const auto file=share::Clone(url,b);Check(file==b/L"게임.e999project","Project file not found after clone.");
 e999::ProjectDocument received;received.Load(file);Check(received.session.objects.size()==document.session.objects.size(),"Received scene differs.");
 Check(Read(b/"Assets/Model.glb")==Read(a/"Assets/Model.glb"),"Binary asset changed.");Check(!fs::exists(b/"Private/secret.txt"),"Ignored file was shared.");
 bool busy=false;try{share::Clone(url,b);}catch(const std::runtime_error&){busy=true;}Check(busy,"Clone into a non-empty folder.");

 // Different files merge on their own.
 Write(a/"Scripts/FromA.rb","a\n");auto first=share::Sync(a,"from A","Author A");Check(!first.changed&&first.conflicts.isEmpty(),"Nothing to merge yet.");
 Write(b/"Scripts/FromB.rb","b\n");auto second=share::Sync(b,"from B","Author B");Check(second.changed&&second.conflicts.isEmpty()&&fs::exists(b/"Scripts/FromA.rb"),"B did not receive A's file.");
 auto third=share::Sync(a,"","Author A");Check(third.changed&&fs::exists(a/"Scripts/FromB.rb"),"A did not receive B's file.");
 Check(!share::Sync(a,"","Author A").changed,"An idle sync reported changes.");

 // Different lines of one script merge too.
 Write(a/"Scripts/Shared.rb","ONE\ntwo\nthree\n");share::Sync(a,"","");Write(b/"Scripts/Shared.rb","one\ntwo\nTHREE\n");Check(share::Sync(b,"","").conflicts.isEmpty()&&Read(b/"Scripts/Shared.rb")=="ONE\ntwo\nTHREE\n","Script lines did not merge.");share::Sync(a,"","");

 // Both change the scene: stopped, nothing pushed, the file is whole and not full of markers.
 const auto scene=L"게임.e999project";const auto base=Read(a/scene);Write(a/scene,base+"\n# A\n");share::Sync(a,"","");Write(b/scene,base+"\n# B\n");
 auto clash=share::Sync(b,"","");Check(clash.conflicts.size()==1&&clash.conflicts.front()==QString::fromStdWString(scene),"Scene conflict not reported.");Check(Read(b/scene)==base+"\n# B\n","Conflict markers entered the scene.");
 // Syncing again before choosing must not commit the conflict.
 Check(share::Sync(b,"","").conflicts.size()==1,"A second sync swallowed the conflict.");
 // Abort keeps the user's version; choosing later still works.
 share::Abort(b);Check(Read(b/scene)==base+"\n# B\n","Abort lost local work.");
 clash=share::Sync(b,"","");Check(clash.conflicts.size()==1,"Conflict did not return after abort.");
 auto kept=share::Resolve(b,{{clash.conflicts.front(),true}});Check(kept.changed&&Read(b/scene)==base+"\n# B\n","Keep mine.");
 Check(share::Sync(a,"","").changed&&Read(a/scene)==base+"\n# B\n","Resolution did not reach A.");

 // Take theirs.
 Write(a/scene,base+"\n# A2\n");share::Sync(a,"","");Write(b/scene,base+"\n# B2\n");clash=share::Sync(b,"","");Check(clash.conflicts.size()==1,"Second conflict.");share::Resolve(b,{{clash.conflicts.front(),false}});Check(Read(b/scene)==base+"\n# A2\n","Take theirs.");share::Sync(a,"","");

 // One side deleted what the other edited; both choices work.
 Write(a/"Scripts/Gone.rb","x\n");share::Sync(a,"","");share::Sync(b,"","");fs::remove(a/"Scripts/Gone.rb");share::Sync(a,"","");Write(b/"Scripts/Gone.rb","edited\n");clash=share::Sync(b,"","");Check(clash.conflicts.size()==1,"Delete conflict.");share::Resolve(b,{{clash.conflicts.front(),false}});Check(!fs::exists(b/"Scripts/Gone.rb"),"Taking the delete.");share::Sync(a,"","");
 Write(a/"Scripts/Back.rb","x\n");share::Sync(a,"","");share::Sync(b,"","");fs::remove(a/"Scripts/Back.rb");share::Sync(a,"","");Write(b/"Scripts/Back.rb","edited\n");clash=share::Sync(b,"","");share::Resolve(b,{{clash.conflicts.front(),true}});Check(Read(b/"Scripts/Back.rb")=="edited\n","Keeping the edit over a delete.");
 Check(share::Sync(a,"","").changed&&Read(a/"Scripts/Back.rb")=="edited\n","Kept file did not reach A.");

 // Files GitHub would refuse are named.
 {std::ofstream big(a/"Assets/Big.bin",std::ios::binary);big.seekp(101ll*1024*1024);big.put(0);}auto large=share::Sync(a,"","");Check(large.large.contains("Assets/Big.bin"),"Large file not reported.");
 std::cout<<"Project share: share, clone, merges, conflicts, abort and address checks passed.\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
