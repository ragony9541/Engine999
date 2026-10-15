#include "AssetService.h"
#include "Engine/assets/E999File.h"
#include "Engine/assets/HairCurves.h"
#include "Engine/assets/NtcCompanion.h"
#include "Engine/authoring/ProjectDocument.h"
#include "Tools/E999Converter/Converter.h"
#include <Windows.h>
#include <set>
#include <map>
#include <algorithm>
#include <stdexcept>
namespace e999 {
namespace {
void Need(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
void NoLinks(const std::filesystem::path& source){auto path=std::filesystem::absolute(source).lexically_normal();for(auto p=path;!p.empty()&&p!=p.root_path();p=p.parent_path()){auto attributes=GetFileAttributesW(p.c_str());Need(attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&FILE_ATTRIBUTE_REPARSE_POINT),"Asset import does not follow links/junctions.");}}
std::filesystem::path Unique(std::filesystem::path file){auto parent=file.parent_path(),stem=file.stem(),ext=file.extension();for(unsigned i=1;std::filesystem::exists(file)||std::filesystem::exists(NtcCompanion(file))||std::filesystem::exists(HairCurveSidecar(file))||std::filesystem::exists(parent/(file.stem().wstring()+L"_textures"));++i)file=parent/(stem.wstring()+L"_"+std::to_wstring(i)+ext.wstring());return file;}
bool TextureFile(const std::filesystem::path& file){auto ext=file.extension().wstring();std::transform(ext.begin(),ext.end(),ext.begin(),[](auto c){return wchar_t(towlower(c));});return ext==L".png"||ext==L".jpg"||ext==L".jpeg"||ext==L".bmp";}
void ValidateNtc(const std::filesystem::path& image){auto companion=NtcCompanion(image);if(std::filesystem::exists(companion)){NoLinks(companion);ValidateNtcCompanion(image);}}
void CopyNtc(const std::filesystem::path& source,const std::filesystem::path& destination){if(std::filesystem::is_regular_file(NtcCompanion(source)))std::filesystem::copy_file(NtcCompanion(source),NtcCompanion(destination));}
std::set<std::string> References(const ModelAsset& model){std::set<std::string> paths;for(auto& material:model.materials)for(auto* path:{&material.albedoTexture,&material.normalTexture,&material.roughnessTexture,&material.metallicTexture})if(!path->empty())paths.insert(*path);return paths;}
}
std::string AssetService::EnsureBasicPlane(const std::filesystem::path& root){
 auto file=root/L"Assets/Primitives/BasicFloor.E999";if(std::filesystem::exists(file))return "Assets/Primitives/BasicFloor.E999";
 std::filesystem::create_directories(file.parent_path());NoLinks(file.parent_path());ModelAsset asset;AssetMesh mesh;mesh.name="BasicFloor";
 for(auto point:std::vector<std::array<float,3>>{{-5,0,-5},{5,0,-5},{5,0,5},{-5,0,5}}){AssetVertex vertex;vertex.position=point;vertex.normal={0,1,0};vertex.uv={(point[0]+5)/10,(point[2]+5)/10};mesh.vertices.push_back(vertex);}mesh.indices={0,2,1,0,3,2};asset.meshes.push_back(mesh);AssetMaterial material;material.name="Floor";material.baseColor={.45f,.45f,.45f,1};material.roughness=.8f;material.doubleSided=true;asset.materials.push_back(material);AssetObject object;object.name="BasicFloor";asset.objects.push_back(object);E999File::Save(file,asset);return "Assets/Primitives/BasicFloor.E999";
}
ImportedAsset AssetService::Import(const std::filesystem::path& input,const std::filesystem::path& project){
 auto source=std::filesystem::absolute(input).lexically_normal(),root=std::filesystem::absolute(project).lexically_normal();Need(std::filesystem::is_regular_file(source),"Asset input is not a file.");NoLinks(source);Need(std::filesystem::file_size(source)<=512ull*1024*1024,"Asset input exceeds 512 MiB.");auto ext=source.extension().wstring();std::transform(ext.begin(),ext.end(),ext.begin(),[](auto c){return wchar_t(towlower(c));});bool glb=ext==L".glb",curves=ext==L".e999curves",model=glb||curves||ext==L".e999";Need(model||ext==L".png"||ext==L".jpg"||ext==L".jpeg"||ext==L".bmp"||ext==L".wav"||ext==L".mp3"||ext==L".m4a"||ext==L".wma"||ext==L".e999anim","Supported imports: GLB, E999CURVES, E999, textures, WAV/MP3/M4A/WMA and E999ANIM.");
 auto already=source.lexically_relative(root);if(!glb&&!curves&&ProjectDocument::AssetPath(already.generic_u8string()))return {already.generic_u8string(),{}};
 auto folder=root/L"Assets"/(model?L"Models":(ext==L".wav"||ext==L".mp3"||ext==L".m4a"||ext==L".wma")?L"Audio":ext==L".e999anim"?L"Animations":L"Textures");std::filesystem::create_directories(folder);NoLinks(folder);auto destination=Unique(folder/(source.stem().wstring()+(model?L".E999":source.extension().wstring())));ImportedAsset result;
 if(curves){E999File::Save(destination,LoadHairCurves(source));try{std::filesystem::copy_file(source,HairCurveSidecar(destination));}catch(...){std::error_code ignored;std::filesystem::remove(destination,ignored);throw;}}
 else if(glb){auto converted=ConvertGlb(source,destination);result.warnings=converted.warnings;}
 else if(model){auto asset=E999File::Load(source);auto texturePaths=References(asset);auto dependencies=folder/(destination.stem().wstring()+L"_textures");unsigned index=0;std::map<std::string,std::string> names;for(auto& path:texturePaths){auto original=source.parent_path()/std::filesystem::u8path(path);Need(std::filesystem::is_regular_file(original),"Model texture dependency is missing.");NoLinks(original);ValidateNtc(original);auto name=std::to_string(++index)+"_"+original.filename().u8string();names[path]=(dependencies.filename()/std::filesystem::u8path(name)).generic_u8string();}
  // Validate all dependencies before publishing anything. Import copies never overwrite sources.
  auto curveCompanion=HairCurveSidecar(source);if(std::filesystem::exists(curveCompanion)){NoLinks(curveCompanion);ReadHairCurveData(curveCompanion);}
  Need(texturePaths.empty()||!std::filesystem::exists(dependencies),"A model texture folder already exists; choose another source filename.");try{if(!texturePaths.empty())std::filesystem::create_directory(dependencies);for(auto& path:texturePaths){auto original=source.parent_path()/std::filesystem::u8path(path),copy=folder/std::filesystem::u8path(names.at(path));std::filesystem::copy_file(original,copy);CopyNtc(original,copy);}for(auto& material:asset.materials)for(auto* path:{&material.albedoTexture,&material.normalTexture,&material.roughnessTexture,&material.metallicTexture})if(!path->empty())*path=names.at(*path);E999File::Save(destination,asset);if(std::filesystem::is_regular_file(curveCompanion))std::filesystem::copy_file(curveCompanion,HairCurveSidecar(destination));}
  catch(...){std::error_code ignored;std::filesystem::remove(destination,ignored);std::filesystem::remove(HairCurveSidecar(destination),ignored);for(auto& path:names){auto copy=folder/std::filesystem::u8path(path.second);std::filesystem::remove(copy,ignored);std::filesystem::remove(NtcCompanion(copy),ignored);}std::filesystem::remove(dependencies,ignored);throw;}
 }else {if(TextureFile(source))ValidateNtc(source);std::filesystem::copy_file(source,destination);try{if(TextureFile(source))CopyNtc(source,destination);}catch(...){std::error_code ignored;std::filesystem::remove(destination,ignored);throw;}}
 result.reference=destination.lexically_relative(root).generic_u8string();return result;
}
ImportedAsset AssetService::Reimport(const std::filesystem::path& input,const std::filesystem::path& root,const std::string& reference,bool keepEditedClips){
 Need(ProjectDocument::AssetPath(reference),"Select a project model to replace.");auto target=root/std::filesystem::u8path(reference);NoLinks(target);Need(target.extension()==L".E999"||target.extension()==L".e999","Reimport requires an E999 destination.");
 auto source=std::filesystem::absolute(input).lexically_normal();auto extension=source.extension().wstring();std::transform(extension.begin(),extension.end(),extension.begin(),[](auto c){return wchar_t(towlower(c));});Need(extension==L".glb"||extension==L".e999"||extension==L".e999curves","Reimport source must be GLB / E999 / E999CURVES.");Need(source!=std::filesystem::absolute(target).lexically_normal(),"Choose the Blender GLB or a separate source model.");
 auto old=E999File::Load(target);auto replacement=Import(source,root);auto freshPath=root/std::filesystem::u8path(replacement.reference);auto fresh=E999File::Load(freshPath);
 // The new texture folder is unique. Publishing never replaces textures used by the old model.
 for(auto& material:fresh.materials)for(auto* path:{&material.albedoTexture,&material.normalTexture,&material.roughnessTexture,&material.metallicTexture})if(!path->empty()){
  auto absolute=freshPath.parent_path()/std::filesystem::u8path(*path);auto relative=absolute.lexically_relative(target.parent_path());Need(!relative.empty()&&relative.generic_u8string().find("..")!=0,"Reimport texture must remain beside the model.");*path=relative.generic_u8string();}
 if(keepEditedClips&&!old.clips.empty()){
  Need(old.bones.size()==fresh.bones.size(),"Skeleton changed. Retry with Keep edited clips disabled.");
  for(size_t i=0;i<old.bones.size();++i)Need(old.bones[i].name==fresh.bones[i].name&&old.bones[i].parent==fresh.bones[i].parent,"Skeleton changed. Retry with Keep edited clips disabled.");
  for(auto& clip:old.clips){auto match=std::find_if(fresh.clips.begin(),fresh.clips.end(),[&](auto& c){return c.name==clip.name;});if(match==fresh.clips.end())fresh.clips.push_back(clip);else *match=clip;}
 }
 E999File::Validate(fresh);auto pending=target;pending+=L".pending";auto backup=target;backup+=L".previous";
 E999File::Save(pending,fresh);std::filesystem::copy_file(target,backup,std::filesystem::copy_options::overwrite_existing);
 auto freshCurve=HairCurveSidecar(freshPath),targetCurve=HairCurveSidecar(target),pendingCurve=targetCurve,backupCurve=targetCurve;pendingCurve+=L".pending";backupCurve+=L".previous";
 bool hadCurve=std::filesystem::is_regular_file(targetCurve),newCurve=std::filesystem::is_regular_file(freshCurve);
 if(hadCurve){NoLinks(targetCurve);std::filesystem::copy_file(targetCurve,backupCurve,std::filesystem::copy_options::overwrite_existing);}
 if(newCurve){NoLinks(freshCurve);ReadHairCurveData(freshCurve);std::filesystem::copy_file(freshCurve,pendingCurve,std::filesystem::copy_options::overwrite_existing);}
 try{
  if(newCurve){if(!MoveFileExW(pendingCurve.c_str(),targetCurve.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Cannot publish curve companion.");}
  else if(hadCurve)std::filesystem::remove(targetCurve);
  if(!MoveFileExW(pending.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Cannot publish reimport. Original model kept.");
 }catch(...){std::error_code ignored;std::filesystem::remove(pending,ignored);std::filesystem::remove(pendingCurve,ignored);if(hadCurve)std::filesystem::copy_file(backupCurve,targetCurve,std::filesystem::copy_options::overwrite_existing,ignored);else std::filesystem::remove(targetCurve,ignored);throw;}
 if(freshPath!=target&&std::filesystem::absolute(freshPath).lexically_normal()!=source){std::filesystem::remove(freshPath);if(newCurve)std::filesystem::remove(freshCurve);}replacement.reference=reference;return replacement;
}
void AssetService::Rename(const std::filesystem::path& root,const std::string& reference,const std::string& name){Need(ProjectDocument::AssetPath(reference),"Invalid asset reference.");auto original=root/std::filesystem::u8path(reference),filename=std::filesystem::u8path(name);Need(filename==filename.filename()&&!name.empty()&&name.find_first_of("\\/:\r\n") ==std::string::npos,"Choose a simple asset filename.");Need(filename.extension()==original.extension(),"Keep the asset file extension.");NoLinks(original);auto destination=original.parent_path()/filename;Need(!std::filesystem::exists(destination),"Asset filename already exists.");auto curve=TextureFile(original)?NtcCompanion(original):HairCurveSidecar(original),renamedCurve=TextureFile(destination)?NtcCompanion(destination):HairCurveSidecar(destination);bool companion=std::filesystem::is_regular_file(curve);if(companion){NoLinks(curve);Need(!std::filesystem::exists(renamedCurve),"Curve companion filename already exists.");}std::filesystem::rename(original,destination);try{if(companion)std::filesystem::rename(curve,renamedCurve);}catch(...){std::error_code ignored;std::filesystem::rename(destination,original,ignored);throw;}}
}
