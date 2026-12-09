#define NOMINMAX
#include "ExportService.h"
#include <fstream>
#include <sstream>
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/scripting/NativeModule.h"
#include "Engine/gameplay/GameServices.h"
#include "Engine/renderer/resources/TextureCooking.h"
#include <windows.h>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <regex>
#include <atomic>
#include <future>
#include <set>
#include <thread>
#include <tuple>
#include <cwctype>
#include "Engine/assets/E999File.h"
#include <stdexcept>

namespace e999 {
namespace {
void Need(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
void Cleanup(const std::filesystem::path& staging,const std::filesystem::path& parent){std::error_code ignored;auto absolute=std::filesystem::absolute(staging,ignored).lexically_normal();auto allowed=std::filesystem::absolute(parent,ignored).lexically_normal();if(ignored||absolute.parent_path()!=allowed||absolute==allowed)return;auto attributes=GetFileAttributesW(absolute.c_str());if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))return;std::filesystem::remove_all(absolute,ignored);}
void Add(std::vector<package::Source>& files,const std::filesystem::path& file,const std::string& name){Need(std::filesystem::is_regular_file(file),"Export runtime is incomplete. Build the Release Editor/Engine first.");Need(!(GetFileAttributesW(file.c_str())&FILE_ATTRIBUTE_REPARSE_POINT),"Export does not follow links/junctions.");files.push_back({file,name});}
// "<source>.<srgb|linear>[.aN].bc7.dds" older than its source is ignored at load time; do not ship it.
bool StaleCookedTexture(const std::filesystem::path& file){auto name=file.filename().wstring();const std::wstring suffix=L".bc7.dds";if(name.size()<=suffix.size()||name.compare(name.size()-suffix.size(),suffix.size(),suffix))return false;name.resize(name.size()-suffix.size());auto dot=name.rfind(L'.');if(dot!=std::wstring::npos&&name.compare(dot,2,L".a")==0)name.resize(dot);for(const wchar_t* space:{L".srgb",L".linear"}){std::wstring tag=space;if(name.size()>tag.size()&&name.compare(name.size()-tag.size(),tag.size(),tag)==0){auto source=file.parent_path()/name.substr(0,name.size()-tag.size());return !texturecook::IsFresh(source,file);}}return false;}
void Tree(std::vector<package::Source>& files,const std::filesystem::path& root,const std::string& prefix,bool required=true,bool skipEditorBackups=false){if(!std::filesystem::exists(root)){Need(!required,"Required export directory is missing.");return;}Need(!(GetFileAttributesW(root.c_str())&FILE_ATTRIBUTE_REPARSE_POINT),"Export does not follow links/junctions.");for(auto& entry:std::filesystem::recursive_directory_iterator(root)){Need(!(GetFileAttributesW(entry.path().c_str())&FILE_ATTRIBUTE_REPARSE_POINT),"Export does not follow links/junctions.");if(entry.is_regular_file()){auto name=entry.path().filename().wstring();if(skipEditorBackups&&(entry.path().extension()==L".previous"||entry.path().extension()==L".pending"||entry.path().extension()==L".draft"||entry.path().extension()==L".tmp"||entry.path().extension()==L".e999body"||(name.size()>12&&name.substr(name.size()-12)==L".motion.json")||StaleCookedTexture(entry.path())))continue;Add(files,entry.path(),prefix+"/"+package::Utf8(entry.path().lexically_relative(root)));}}}
void Runtime(std::vector<package::Source>& files,const std::filesystem::path& root){
 for(auto name:{"sl.interposer.dll","sl.common.dll","sl.dlss.dll","sl.dlss_d.dll","sl.dlss_g.dll","sl.reflex.dll","sl.pcl.dll","nvngx_dlss.dll","nvngx_dlssd.dll","nvngx_dlssg.dll","nvngx_dlss.license.txt","reflex.license.txt","sl.license.txt","rtxdi.license.txt","nrd.license.txt","nvapi.license.txt","rtxmg.license.txt","recastnavigation.license.txt","tinyexr.license.txt","miniz.license.txt","stb.license.txt","nvflow.dll","nvflowext.dll","physx-flow.license.txt"})Add(files,root/name,name);

 if(std::filesystem::is_regular_file(root/"NRC_D3D12.dll"))for(auto name:{"NRC_D3D12.dll","cudart64_12.dll","nvrtc-builtins64_128.dll","nvrtc64_120_0.dll","nrc.license.txt"})Add(files,root/name,name);
 if(std::filesystem::is_regular_file(root/"omm-lib.dll"))for(auto name:{"omm-lib.dll","omm.license.txt"})Add(files,root/name,name);
 if(std::filesystem::is_regular_file(root/"libntc.dll"))for(auto name:{"libntc.dll","ntc.license.txt","ntc.thirdparty.txt"})Add(files,root/name,name);
 Add(files,root/"Engine.exe","Engine.exe");Add(files,root/"PhysXGpu.dll","PhysXGpu.dll");Add(files,root/"d3dcompiler_47.dll","d3dcompiler_47.dll");
 // Only distributable release CRT files staged by CMake. Never copy arbitrary system DLLs.
 for(auto name:{"msvcp140.dll","msvcp140_1.dll","msvcp140_2.dll","msvcp140_atomic_wait.dll","msvcp140_codecvt_ids.dll","vcruntime140.dll","vcruntime140_1.dll","vcruntime140_threads.dll","concrt140.dll"})Add(files,root/"Runtime/VC"/name,name);
 Tree(files,root/"Shaders","Shaders");
 // Shader source stays private; the engine loads the precompiled .cso files.
 files.erase(std::remove_if(files.begin(),files.end(),[](const package::Source& file){return file.name.rfind("Shaders/",0)==0&&file.name.size()>5&&file.name.compare(file.name.size()-5,5,".hlsl")==0;}),files.end());
 Tree(files,root/"Runtime/ruby","Runtime/ruby");Tree(files,root/"Assets/Environments","Assets/Environments");Tree(files,root/"Assets/Textures","Assets/Textures");Add(files,root/"Assets/DemoCube.E999","Assets/DemoCube.E999");Add(files,root/"Assets/Studio/Worker.rb","Assets/Studio/Worker.rb");Add(files,root/"Assets/Studio/GameServices.rb","Assets/Studio/GameServices.rb");Add(files,root/"Assets/Studio/Gameplay.rb","Assets/Studio/Gameplay.rb");Add(files,root/"Assets/Editor/Licenses/PhysX.txt","Licenses/PhysX.txt");
}
}
// Which NVIDIA runtimes a game's scripts can use. NRC (CUDA/NVRTC, ~95 MB) and frame generation are
// off in every preset, so they ship only when a script enables them. DLSS SR and ray reconstruction
// are on in every preset (Worker.rb RT_BASE), so they ship unless the scripts only ever switch them
// off with a literal false / 0 / nil (or dlss_quality :off). Any other assignment, including
// variables, keeps the runtime. A missing runtime only disables that feature, as on GPUs without it.
RuntimeUse ExportService::UsedRuntimes(const std::string& text){
 auto stripped=std::regex_replace(text,std::regex("#[^\\n]*"),""); // comments document every option
 const auto assignment=[](const std::string& key,const std::string& value){return std::regex(std::string("[\"':.]?\\b")+key+"\\b[\"']?\\s*(=>|:|=)(?!=)\\s*"+value);};
 auto enabled=[&](const char* key){return std::regex_search(stripped,assignment(key,"(?!false\\b|0\\b|nil\\b)\\S"));};
 auto disabled=[&](const char* key){return std::regex_search(stripped,assignment(key,"(false\\b|0\\b|nil\\b)"));};
 // Legacy flat API: graphics.dlss_quality / graphics.frame_multiplier (graphics.rt.* follow rt.dlss / rt.frame_generation).
 auto flat=[&](const std::string& key,const std::string& off){return std::regex_search(stripped,std::regex("(graphics\\.|[\"'])"+key+"[\"']?\\s*(=>|=)(?!=)\\s*(?!"+off+")\\S|\\b"+key+":\\s+(?!"+off+")\\S"));};
 auto flatOff=[&](const std::string& key,const std::string& off){return std::regex_search(stripped,std::regex("(graphics\\.|[\"'])"+key+"[\"']?\\s*(=>|=)(?!=)\\s*("+off+")|\\b"+key+":\\s+("+off+")"));};
 const std::string qualityOff="0\\b|:off\\b|[\"']off[\"']|false\\b|nil\\b";
 RuntimeUse use;
 use.nrc=enabled("(rt_)?nrc");
 const bool dlssOff=disabled("(rt_)?dlss")||flatOff("dlss_quality",qualityOff);
 use.dlss=!dlssOff||enabled("(rt_)?dlss")||flat("dlss_quality",qualityOff);
 use.rayReconstruction=use.dlss&&(!disabled("(rt_)?ray_reconstruction")||enabled("(rt_)?ray_reconstruction"));
 use.frameGeneration=enabled("(rt_)?frame_generation")||flat("frame_multiplier","[01]\\b|false\\b|nil\\b");
 return use;
}
// BC7 companions for every texture the project uses (model materials and inspector maps), so a game
// never decodes PNG/JPEG at load. Missing or stale companions are cooked here, in parallel; textures
// the encoder cannot compress (sizes not a multiple of 4) ship as they are.
unsigned ExportService::CookTextures(const std::filesystem::path& root,const std::vector<AuthoringObject>& objects){
 using Key=std::tuple<std::filesystem::path,TextureColorSpace,float>;std::set<Key> wanted;
 auto want=[&](const std::filesystem::path& file,TextureColorSpace space,float cutoff){if(!file.empty()&&std::filesystem::is_regular_file(file))wanted.insert({std::filesystem::absolute(file).lexically_normal(),space,cutoff});};
 if(std::filesystem::exists(root/"Assets"))for(auto& entry:std::filesystem::recursive_directory_iterator(root/"Assets")){
  if(!entry.is_regular_file())continue;auto extension=entry.path().extension().wstring();for(auto& c:extension)c=wchar_t(towlower(c));if(extension!=L".e999")continue;
  ModelAsset asset;try{asset=E999File::Load(entry.path());}catch(const std::exception&){continue;}const auto directory=entry.path().parent_path();
  auto at=[&](const std::string& relative){return relative.empty()?std::filesystem::path{}:directory/std::filesystem::u8path(relative);};
  for(auto& m:asset.materials){want(at(m.albedoTexture),TextureColorSpace::SRGB,m.alphaMasked?m.alphaCutoff:0.f);want(at(m.emissiveTexture),TextureColorSpace::SRGB,0);
   for(auto* map:{&m.normalTexture,&m.roughnessTexture,&m.metallicTexture,&m.occlusionTexture})want(at(*map),TextureColorSpace::Linear,0);}}
 for(auto& o:objects){auto at=[&](const std::string& relative){return relative.empty()?std::filesystem::path{}:root/std::filesystem::u8path(relative);};
  want(at(o.albedo),TextureColorSpace::SRGB,0);for(auto* map:{&o.normal,&o.roughnessMap,&o.metallicMap})want(at(*map),TextureColorSpace::Linear,0);}
 std::vector<Key> work;for(auto& key:wanted){const auto& [file,space,cutoff]=key;if(!texturecook::IsFresh(file,texturecook::CompanionPath(file,space,cutoff)))work.push_back(key);}
 std::atomic<size_t> next{0};std::atomic<unsigned> cooked{0};std::vector<std::future<void>> workers;const unsigned threads=std::clamp(std::thread::hardware_concurrency()/2,1u,8u);
 for(unsigned t=0;t<threads;++t)workers.push_back(std::async(std::launch::async,[&]{for(size_t i;(i=next++)<work.size();){const auto& [file,space,cutoff]=work[i];if(texturecook::Cook(file,space,cutoff))++cooked;}}));
 for(auto& worker:workers)worker.get();return cooked;
}
namespace {
void TrimUnusedRuntimes(std::vector<package::Source>& files,const std::filesystem::path& scripts){
 std::string text;
 if(std::filesystem::exists(scripts))for(auto& entry:std::filesystem::recursive_directory_iterator(scripts))if(entry.is_regular_file()&&entry.path().extension()==L".rb"){std::ifstream input(entry.path(),std::ios::binary);std::ostringstream content;content<<input.rdbuf();text+=content.str();text+='\n';}
 const auto use=ExportService::UsedRuntimes(text);
 std::vector<std::string> drop;
 if(!use.nrc)drop.insert(drop.end(),{"NRC_D3D12.dll","cudart64_12.dll","nvrtc-builtins64_128.dll","nvrtc64_120_0.dll","nrc.license.txt"});
 if(!use.dlss)drop.push_back("nvngx_dlss.dll");if(!use.rayReconstruction)drop.push_back("nvngx_dlssd.dll");if(!use.frameGeneration)drop.push_back("nvngx_dlssg.dll");
 files.erase(std::remove_if(files.begin(),files.end(),[&](const package::Source& file){return std::find(drop.begin(),drop.end(),file.name)!=drop.end();}),files.end());
}
ExportReport Report(const std::vector<package::Source>& files){ExportReport result;result.files=files.size();for(auto& file:files)result.bytes+=std::filesystem::file_size(file.file);return result;}
void Sort(std::vector<package::Source>& files){std::sort(files.begin(),files.end(),[](auto& a,auto& b){return a.name<b.name;});}
void ReleaseOnly(const std::filesystem::path& root){Need(std::filesystem::exists(root/"Runtime/release.ready"),"Game/editor distribution requires a Release runtime. Open the Release Editor or select its bin folder.");}
}
ExportReport ExportService::Game(const std::filesystem::path& runtime,const std::filesystem::path& project,const std::filesystem::path& output,const package::Progress& progress){
 ReleaseOnly(runtime);texturecook::WaitForBackgroundCooks();ProjectDocument document;document.Load(project);document.ValidateAssets();CookTextures(document.root,document.session.objects);Need(std::filesystem::is_regular_file(document.root/"Scripts/Engine.rb"),"Project Scripts/Engine.rb is missing.");for(auto& object:document.session.objects)if(!object.script.empty())Need(std::filesystem::is_regular_file(document.root/"Scripts"/object.script),"An object script referenced by the project is missing.");
 if(std::filesystem::exists(document.root/"Assets"))for(auto& entry:std::filesystem::recursive_directory_iterator(document.root/"Assets"))if(entry.is_regular_file()&&entry.path().extension()==L".e999prefab"){ProjectDocument prefab;std::ifstream source(entry.path(),std::ios::binary);std::ostringstream bytes;bytes<<source.rdbuf();prefab.LoadText(bytes.str(),document.file);prefab.ValidateAssets();for(auto& node:prefab.session.objects)if(!node.script.empty())Need(std::filesystem::is_regular_file(document.root/"Scripts"/node.script),"Prefab script is missing.");}
 auto relative=std::filesystem::absolute(output).lexically_normal().lexically_relative(document.root);Need(relative.empty()||*relative.begin()==L"..","Export outside the project folder to keep generated files out of the project.");
 wchar_t tempFolder[MAX_PATH]{},tempName[MAX_PATH]{};GetTempPathW(MAX_PATH,tempFolder);Need(GetTempFileNameW(tempFolder,L"e99",0,tempName)!=0,"Cannot stage game metadata.");struct MetadataCleanup{std::filesystem::path path;~MetadataCleanup(){DeleteFileW(path.c_str());}} metadata{tempName};{std::ofstream metadataOutput(metadata.path,std::ios::binary);metadataOutput<<document.Serialize();Need(bool(metadataOutput),"Cannot write game metadata.");}std::vector<package::Source> files;Runtime(files,runtime);
 // Released games never ship the Agility preview runtime (development-only licence) or its
 // Neural Shading variant; rt.neural_shading falls back to the analytic BRDF on players' PCs.
 files.erase(std::remove_if(files.begin(),files.end(),[](const package::Source& file){return file.name=="Shaders/PureRtNeural.cso";}),files.end());
 TrimUnusedRuntimes(files,document.root/"Scripts");
 Add(files,metadata.path,"Project/Game.e999project");Add(files,EnsureGameIdentity(document.root),"Project/Game.id");Tree(files,document.root/"Scripts","Project/Scripts");{/* Native game module: built here when stale; the game ships only the DLL (sources stay in the project). */std::string nativeLog;if(std::filesystem::is_directory(document.root/"Native")){Need(NativeModule::EnsureBuilt(document.root,nativeLog),("Native C++ module did not build:\n"+nativeLog).c_str());Add(files,document.root/"Native/bin/Game.dll","Project/Native/bin/Game.dll");}}Tree(files,document.root/"Assets","Project/Assets",false,true);
 // Baked lighting is named after the scene (Lighting/<scene>.e999light). Ship every bake under its own
 // name and, because the main scene ships as Game.e999project, a Game.e999light copy of the main bake.
 {auto mainName=std::filesystem::u8path(document.session.sceneName.empty()?std::string("Scene"):document.session.sceneName).filename();mainName.replace_extension(".e999light");
  const auto mainBake=document.root/"Lighting"/mainName;bool game=false;
  if(std::filesystem::exists(document.root/"Lighting"))for(auto& entry:std::filesystem::directory_iterator(document.root/"Lighting"))if(entry.is_regular_file()&&entry.path().extension()==L".e999light"){game=game||entry.path().filename()==L"Game.e999light";Add(files,entry.path(),"Project/Lighting/"+package::Utf8(entry.path().filename()));}
  if(!game&&std::filesystem::is_regular_file(mainBake))Add(files,mainBake,"Project/Lighting/Game.e999light");}for(auto& entry:std::filesystem::directory_iterator(document.root))if(entry.is_regular_file()&&entry.path().extension()==L".e999project"){ProjectDocument scene;scene.Load(entry.path());scene.ValidateAssets();for(auto& node:scene.session.objects)if(!node.script.empty())Need(std::filesystem::is_regular_file(document.root/"Scripts"/node.script),"Scene script is missing.");auto name=entry.path().filename();if(name==L"Game.e999project"){Need(entry.path()==document.file,"Rename the other Game.e999project scene before export.");continue;}Add(files,entry.path(),"Project/"+package::Utf8(name));}Sort(files);auto report=Report(files);package::Build(runtime/"GameLauncher.exe",files,output,progress);return report;
}
namespace {
// Every file of the editor development kit (folder export, ZIP and installer share this list).
std::vector<package::Source> EditorFiles(const std::filesystem::path& runtime){
 std::vector<package::Source> files;Runtime(files,runtime);Add(files,runtime/"Editor.exe","Editor.exe");Add(files,runtime/"HairConverter.exe","HairConverter.exe");Add(files,runtime/"mikktspace.license.txt","mikktspace.license.txt");Add(files,runtime/"EyeConverter.exe","EyeConverter.exe");Add(files,runtime/"GameLauncher.exe","GameLauncher.exe");Add(files,runtime/"GameExporter.exe","GameExporter.exe");Add(files,runtime/"Runtime/release.ready","Runtime/release.ready");
 for(auto& entry:std::filesystem::directory_iterator(runtime)){auto name=entry.path().filename().wstring();if(entry.is_regular_file()&&name.rfind(L"Qt6",0)==0&&entry.path().extension()==L".dll"&&name.find(L"d.dll")==std::wstring::npos)Add(files,entry.path(),package::Utf8(entry.path().filename()));}
 for(auto name:{"platforms","styles","imageformats","iconengines","networkinformation","tls"})Tree(files,runtime/name,name,false);Tree(files,runtime/"Assets/Editor","Assets/Editor");Tree(files,runtime/"Assets/Studio","Assets/Studio");Tree(files,runtime/"Assets/PhysicsDemo","Assets/PhysicsDemo",false);Tree(files,runtime/"Assets/PhysicsShowcase","Assets/PhysicsShowcase",false);Tree(files,runtime/"Assets/Platformer2D","Assets/Platformer2D",false);Tree(files,runtime/"Assets/GameplayDemo","Assets/GameplayDemo",false);Tree(files,runtime/"Assets/GameSystemsDemo","Assets/GameSystemsDemo",false);Tree(files,runtime/"Assets/SkeletalDemo","Assets/SkeletalDemo",false);Tree(files,runtime/"Assets/GameplayAdvancedDemo","Assets/GameplayAdvancedDemo",false);Tree(files,runtime/"Assets/RtDlssDemo","Assets/RtDlssDemo",false);Tree(files,runtime/"Runtime/VC","Runtime/VC");Tree(files,runtime/"Sdk","Sdk");
 // Ship user guides only; engine design and research notes stay in the source tree.
 for(auto name:{"ScriptGuide.md","EditorUserGuide.md","EditorSaving.md","EditorWorkflow.md","SceneEditing.md","SceneLightingCamera.md","SceneTransforms.md","Gameplay.md","GameSystems.md","SkeletalAnimation.md","ProductionTools.md","Exporting.md","E999Converter.md","AnatomicalEye.md","GpuCompatibility.md","GraphicsReference.md"})if(std::filesystem::is_regular_file(runtime/"Docs"/name))Add(files,runtime/"Docs"/name,std::string("Docs/")+name);
 // Scripts are edited in VS Code: the Engine999 extension (completion, hover, F5 / F9 debugger) installs from here.
 Need(std::filesystem::is_regular_file(runtime/"Tools/vscode/engine999.vsix"),"Tools/vscode/engine999.vsix is missing: build the Engine999VsCode target.");Add(files,runtime/"Tools/vscode/engine999.vsix","Tools/vscode/engine999.vsix");
 // Experimental RTX Neural Shading for development only: Agility 1.721.3-preview runtime and the RTXNS model.
 Tree(files,runtime/"D3D12Preview","D3D12Preview",false);Tree(files,runtime/"Assets/Neural","Assets/Neural",false);
 // Runtime() already includes Worker.rb; avoid duplicates when including the editor templates.
 Sort(files);files.erase(std::unique(files.begin(),files.end(),[](auto& a,auto& b){return a.name==b.name;}),files.end());return files;}
}
ExportReport ExportService::EditorInstaller(const std::filesystem::path& runtime,const std::filesystem::path& output,const package::Progress& progress){
 ReleaseOnly(runtime);auto files=EditorFiles(runtime);auto report=Report(files);package::Build(runtime/"EditorSetup.exe",files,output,progress);return report;}
ExportReport ExportService::EditorKit(const std::filesystem::path& runtime,const std::filesystem::path& output,const package::Progress& progress){
 ReleaseOnly(runtime);Need(!std::filesystem::exists(output),"Choose a new folder for the editor development kit.");auto files=EditorFiles(runtime);auto report=Report(files);auto staging=output;staging+=L".exporting-"+std::to_wstring(GetCurrentProcessId());Need(!std::filesystem::exists(staging),"Editor staging folder exists; choose another output folder.");std::filesystem::create_directories(staging);
 try{for(std::size_t i=0;i<files.size();++i){auto& source=files[i];if(progress&&!progress(i,files.size(),source.name))throw std::runtime_error("Export cancelled.");auto destination=staging/std::filesystem::path(package::Wide(source.name));std::filesystem::create_directories(destination.parent_path());std::filesystem::copy_file(source.file,destination);}if(progress&&!progress(files.size(),files.size(),"Finished"))throw std::runtime_error("Export cancelled.");bool published=false;DWORD publishError=0;for(unsigned attempt=0;attempt<20;++attempt){if(MoveFileExW(staging.c_str(),output.c_str(),MOVEFILE_WRITE_THROUGH)){published=true;break;}publishError=GetLastError();if(publishError!=ERROR_ACCESS_DENIED&&publishError!=ERROR_SHARING_VIOLATION&&publishError!=ERROR_LOCK_VIOLATION)break;Sleep(100);}if(!published)throw std::runtime_error("Cannot publish editor kit. Windows error: "+std::to_string(publishError));}catch(...){
  // Only remove the exact staging tree created by this call, never the requested destination.
  Cleanup(staging,output.parent_path().empty()?std::filesystem::current_path():output.parent_path());throw;
 }return report;
}
ExportReport ExportService::EditorZip(const std::filesystem::path& runtime,const std::filesystem::path& output,const package::Progress& progress){
 auto destination=std::filesystem::absolute(output).lexically_normal();auto parent=destination.parent_path();std::filesystem::create_directories(parent);wchar_t seed[MAX_PATH]{};Need(GetTempFileNameW(parent.c_str(),L"e99",0,seed),"Cannot create editor ZIP staging area.");auto staging=std::filesystem::path(seed);DeleteFileW(seed);auto archive=staging;archive+=L".zip";
 try {
  std::filesystem::create_directory(staging);auto kit=staging/L"Engine999";auto report=EditorKit(runtime,kit,progress);
  // Compress-Archive supports files under 2 GiB. Reject larger files explicitly.
  for(auto& file:std::filesystem::recursive_directory_iterator(staging))if(file.is_regular_file())Need(file.file_size()<2ull*1024*1024*1024,"Editor ZIP cannot contain an individual file of 2 GiB or more; use folder export.");
  auto quoted=[](const std::filesystem::path& path){std::wstring result=L"'";for(auto c:path.wstring()){result+=c;if(c==L'\'')result+=c;}return result+L"'";};
  auto script=L"$ErrorActionPreference='Stop'; $ProgressPreference='SilentlyContinue'; Import-Module (Join-Path $PSHOME 'Modules/Microsoft.PowerShell.Archive/Microsoft.PowerShell.Archive.psd1'); Compress-Archive -LiteralPath "+quoted(kit)+L" -DestinationPath "+quoted(archive)+L" -CompressionLevel Optimal";
  const char* alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";const auto* bytes=reinterpret_cast<const unsigned char*>(script.data());auto size=script.size()*sizeof(wchar_t);std::wstring encoded;for(std::size_t i=0;i<size;i+=3){unsigned value=unsigned(bytes[i])<<16;if(i+1<size)value|=unsigned(bytes[i+1])<<8;if(i+2<size)value|=bytes[i+2];encoded+=wchar_t(alphabet[(value>>18)&63]);encoded+=wchar_t(alphabet[(value>>12)&63]);encoded+=i+1<size?wchar_t(alphabet[(value>>6)&63]):L'=';encoded+=i+2<size?wchar_t(alphabet[value&63]):L'=';}
  wchar_t system[MAX_PATH]{};Need(GetSystemDirectoryW(system,MAX_PATH),"Cannot find Windows PowerShell.");auto powershell=std::filesystem::path(system)/L"WindowsPowerShell/v1.0/powershell.exe";auto command=L"\""+powershell.wstring()+L"\" -NoProfile -NonInteractive -EncodedCommand "+encoded;STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};Need(CreateProcessW(powershell.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,parent.c_str(),&startup,&process),"Cannot start Windows ZIP compression.");CloseHandle(process.hThread);
  bool cancel=false;DWORD wait=WAIT_TIMEOUT;while((wait=WaitForSingleObject(process.hProcess,50))==WAIT_TIMEOUT)if(progress&&!progress(report.files,report.files+1,"Compressing editor ZIP")){cancel=true;TerminateProcess(process.hProcess,2);WaitForSingleObject(process.hProcess,5000);break;}DWORD code=1;GetExitCodeProcess(process.hProcess,&code);CloseHandle(process.hProcess);Need(!cancel,"Export cancelled.");Need(wait==WAIT_OBJECT_0&&code==0,"Editor ZIP compression failed. Use folder export or choose another output path.");if(progress)Need(progress(report.files,report.files+1,"Publishing editor ZIP"),"Export cancelled.");Need(MoveFileExW(archive.c_str(),destination.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH),"Cannot publish editor ZIP (close the existing archive and retry).");Cleanup(staging,parent);return report;
 }catch(...){DeleteFileW(archive.c_str());Cleanup(staging,parent);throw;}
}
}