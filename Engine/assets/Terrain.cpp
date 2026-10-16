#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Terrain.h"
#include "ExrImage.h"
#include <Windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>
namespace e999 {
namespace {
void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error("Terrain: "+message);}
// Same rules as E999 texture paths: relative, forward slashes, no empty/./.. parts.
std::string RelativePath(std::string path){
 while(!path.empty()&&(path.back()==' '||path.back()=='\t'||path.back()=='\r'))path.pop_back();
 Need(!path.empty()&&path.size()<=4096&&path.front()!='/'&&path.find_first_of("\\:")==std::string::npos,"paths must be relative with forward slashes");
 std::size_t begin=0;while(begin<=path.size()){auto end=path.find('/',begin);auto part=path.substr(begin,end==std::string::npos?std::string::npos:end-begin);Need(!part.empty()&&part!="."&&part!="..","invalid path component in "+path);if(end==std::string::npos)break;begin=end+1;}
 return path;
}
std::string Rest(std::istringstream& line){std::string rest;std::getline(line>>std::ws,rest);return RelativePath(rest);}
struct Com{HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);~Com(){if(SUCCEEDED(result))CoUninitialize();}};
// Heights as 0..65535. 16-bit gray sources stay exact; 8-bit sources are widened.
std::vector<std::uint16_t> ReadHeightmap(const std::filesystem::path& file,unsigned& width,unsigned& height){
 auto extension=file.extension().wstring();std::transform(extension.begin(),extension.end(),extension.begin(),[](wchar_t c){return wchar_t(towlower(c));});
 if(extension==L".r16"||extension==L".raw"){
  std::ifstream input(file,std::ios::binary|std::ios::ate);Need(bool(input),"cannot open heightmap "+file.u8string());auto bytes=std::size_t(input.tellg());
  auto side=unsigned(std::lround(std::sqrt(double(bytes/2))));Need(bytes==std::size_t(side)*side*2&&side>=2,"raw heightmaps must be square 16-bit little-endian");
  std::vector<std::uint16_t> values(std::size_t(side)*side);input.seekg(0);input.read(reinterpret_cast<char*>(values.data()),std::streamsize(bytes));Need(bool(input),"heightmap read failed");width=height=side;return values;
 }
 // Float EXR (first channel, 0..1 = 0..height; clamped and stored at the same 16-bit precision).
 if(extension==L".exr"){
  auto image=LoadExrImage(file,std::size_t(TerrainDescription::MaxSamples)*TerrainDescription::MaxSamples);width=unsigned(image.width);height=unsigned(image.height);
  Need(width>=2&&height>=2&&width<=TerrainDescription::MaxSamples&&height<=TerrainDescription::MaxSamples,"heightmap must be 2..4097 samples per side");
  std::vector<std::uint16_t> values(std::size_t(width)*height);for(std::size_t i=0;i<values.size();++i)values[i]=std::uint16_t(std::lround(std::clamp(image.rgba[i*4],0.f,1.f)*65535));return values;
 }
 Com com;if(FAILED(com.result)&&com.result!=RPC_E_CHANGED_MODE)throw std::runtime_error("COM initialization failed.");
 auto check=[&](HRESULT result){Need(SUCCEEDED(result),"cannot decode heightmap "+file.u8string());};
 Microsoft::WRL::ComPtr<IWICImagingFactory> factory;check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(factory.GetAddressOf())));
 Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;check(factory->CreateDecoderFromFilename(file.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,decoder.GetAddressOf()));
 Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;check(decoder->GetFrame(0,frame.GetAddressOf()));check(frame->GetSize(&width,&height));
 WICPixelFormatGUID format;check(frame->GetPixelFormat(&format));
 const bool wide=format==GUID_WICPixelFormat16bppGray||format==GUID_WICPixelFormat48bppRGB||format==GUID_WICPixelFormat64bppRGBA||format==GUID_WICPixelFormat64bppRGB;
 Microsoft::WRL::ComPtr<IWICFormatConverter> converter;check(factory->CreateFormatConverter(converter.GetAddressOf()));
 check(converter->Initialize(frame.Get(),wide?GUID_WICPixelFormat16bppGray:GUID_WICPixelFormat8bppGray,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
 Need(width>=2&&height>=2&&width<=TerrainDescription::MaxSamples&&height<=TerrainDescription::MaxSamples,"heightmap must be 2..4097 samples per side");
 std::vector<std::uint16_t> values(std::size_t(width)*height);
 if(wide)check(converter->CopyPixels(nullptr,width*2,UINT(values.size()*2),reinterpret_cast<BYTE*>(values.data())));
 else{std::vector<std::uint8_t> narrow(values.size());check(converter->CopyPixels(nullptr,width,UINT(narrow.size()),narrow.data()));for(size_t i=0;i<narrow.size();++i)values[i]=std::uint16_t(narrow[i]*257);}
 return values;
}
struct Cached{std::filesystem::file_time_type descriptor,heightmap;std::shared_ptr<const TerrainData> data;};
}
bool IsTerrainFile(const std::filesystem::path& path){auto extension=path.extension().wstring();std::transform(extension.begin(),extension.end(),extension.begin(),[](wchar_t c){return wchar_t(towlower(c));});return extension==L".e999terrain";}
TerrainDescription ReadTerrainDescription(const std::filesystem::path& file){
 std::ifstream input(file,std::ios::binary);Need(bool(input),"cannot open "+file.u8string());std::string header;std::getline(input,header);while(!header.empty()&&header.back()=='\r')header.pop_back();Need(header=="E999TERRAIN 1","descriptor must start with E999TERRAIN 1");
 TerrainDescription d;std::string text;bool size=false;
 while(std::getline(input,text)){std::istringstream line(text);std::string key;if(!(line>>key)||key[0]=='#')continue;
  if(key=="heightmap")d.heightmap=Rest(line);else if(key=="splat")d.splat=Rest(line);
  else if(key=="size"){Need(bool(line>>d.sizeX>>d.sizeZ),"size needs X and Z metres");size=true;}
  else if(key=="height")Need(bool(line>>d.height),"height needs metres");
  else if(key=="chunk")Need(bool(line>>d.chunk),"chunk needs a quad count");
  // layer <metres per repeat> <roughness 0..1> <albedo path>; normal <layer index> <path>
  else if(key=="layer"){TerrainLayer layer;Need(bool(line>>layer.meters>>layer.roughness),"layer needs metres and roughness before the albedo path");layer.albedo=Rest(line);Need(d.layers.size()<TerrainDescription::MaxLayers,"at most four layers");d.layers.push_back(layer);}
  else if(key=="normal"){unsigned index=0;Need(bool(line>>index)&&index<d.layers.size(),"normal needs a declared layer index");d.layers[index].normal=Rest(line);}
  else Need(false,"unknown key "+key);
 }
 Need(!d.heightmap.empty()&&size,"heightmap and size are required");
 Need(std::isfinite(d.sizeX)&&std::isfinite(d.sizeZ)&&d.sizeX>=1&&d.sizeZ>=1&&d.sizeX<=100000&&d.sizeZ<=100000,"size must be 1..100000 m");
 Need(std::isfinite(d.height)&&d.height>=0&&d.height<=10000,"height must be 0..10000 m");Need(d.chunk>=8&&d.chunk<=256,"chunk must be 8..256 quads");
 for(auto& layer:d.layers)Need(std::isfinite(layer.meters)&&layer.meters>=.01f&&layer.meters<=10000&&std::isfinite(layer.roughness)&&layer.roughness>=.045f&&layer.roughness<=1,"layer metres 0.01..10000, roughness 0.045..1");
 Need(d.layers.size()<=1||!d.splat.empty(),"several layers need a splat map");
 return d;
}
void WriteTerrainDescription(const std::filesystem::path& file,const TerrainDescription& d){
 std::ostringstream out;out<<"E999TERRAIN 1\n# Paths are relative to this file. RGBA splat channels weight layers 0..3.\nheightmap "<<RelativePath(d.heightmap)<<"\nsize "<<d.sizeX<<' '<<d.sizeZ<<"\nheight "<<d.height<<"\nchunk "<<d.chunk<<'\n';
 if(!d.splat.empty())out<<"splat "<<RelativePath(d.splat)<<'\n';
 for(size_t i=0;i<d.layers.size();++i){out<<"layer "<<d.layers[i].meters<<' '<<d.layers[i].roughness<<' '<<RelativePath(d.layers[i].albedo)<<'\n';if(!d.layers[i].normal.empty())out<<"normal "<<i<<' '<<RelativePath(d.layers[i].normal)<<'\n';}
 auto temporary=file;temporary+=L".tmp";{std::ofstream output(temporary,std::ios::binary|std::ios::trunc);output<<out.str();output.close();Need(bool(output),"cannot write "+file.u8string());}
 std::filesystem::rename(temporary,file);
}
float TerrainData::HeightAt(float x,float z)const{
 float r=std::clamp((x+description.sizeX*.5f)/RowSpacing(),0.f,float(rows-1)),c=std::clamp((z+description.sizeZ*.5f)/ColumnSpacing(),0.f,float(columns-1));
 unsigned r0=std::min(unsigned(r),rows-2),c0=std::min(unsigned(c),columns-2);float fr=r-float(r0),fc=c-float(c0);
 // Matches the render/heightfield split: diagonal from (r0,c0) to (r0+1,c0+1).
 float h00=Sample(r0,c0),h10=Sample(r0+1,c0),h01=Sample(r0,c0+1),h11=Sample(r0+1,c0+1);
 return fc>=fr?h00+(h11-h01)*fr+(h01-h00)*fc:h00+(h10-h00)*fr+(h11-h10)*fc;
}
std::shared_ptr<const TerrainData> LoadTerrain(const std::filesystem::path& file){
 static std::mutex lock;static std::map<std::filesystem::path,Cached> cache;
 auto key=std::filesystem::absolute(file).lexically_normal();auto description=ReadTerrainDescription(key);auto heightmap=key.parent_path()/std::filesystem::u8path(description.heightmap);
 std::error_code error;auto descriptorTime=std::filesystem::last_write_time(key,error),heightTime=std::filesystem::last_write_time(heightmap,error);Need(!error,"missing heightmap "+description.heightmap);
 {std::lock_guard guard(lock);auto found=cache.find(key);if(found!=cache.end()&&found->second.descriptor==descriptorTime&&found->second.heightmap==heightTime)return found->second.data;}
 auto data=std::make_shared<TerrainData>();data->description=description;unsigned width=0,height=0;auto values=ReadHeightmap(heightmap,width,height);
 data->rows=width;data->columns=height;data->samples.resize(values.size());
 for(unsigned row=0;row<width;++row)for(unsigned column=0;column<height;++column)data->samples[size_t(row)*height+column]=std::int16_t(values[size_t(height-1-column)*width+row]>>1);
 std::lock_guard guard(lock);if(cache.size()>8)cache.clear();cache[key]={descriptorTime,heightTime,data};return data;
}
ModelAsset TerrainModel(const TerrainData& t){
 const auto& d=t.description;ModelAsset model;AssetMaterial material;material.name="terrain";material.terrain=true;material.roughness=1;material.terrainSize={d.sizeX,d.sizeZ};material.splatTexture=d.splat;
 for(size_t i=0;i<d.layers.size();++i){material.layerAlbedo[i]=d.layers[i].albedo;material.layerNormal[i]=d.layers[i].normal;material.layerMeters[i]=d.layers[i].meters;material.layerRoughness[i]=d.layers[i].roughness;}
 if(d.layers.empty()){material.roughness=.85f;material.baseColor={.42f,.4f,.36f,1};}
 model.materials.push_back(material);
 const float rowSpacing=t.RowSpacing(),columnSpacing=t.ColumnSpacing(),x0=-d.sizeX*.5f,z0=-d.sizeZ*.5f;
 auto normal=[&](unsigned r,unsigned c){float left=t.Sample(r?r-1:r,c),right=t.Sample(std::min(r+1,t.rows-1),c),back=t.Sample(r,c?c-1:c),front=t.Sample(r,std::min(c+1,t.columns-1));
  float dx=(right-left)/(float((std::min(r+1,t.rows-1))-(r?r-1:r))*rowSpacing),dz=(front-back)/(float((std::min(c+1,t.columns-1))-(c?c-1:c))*columnSpacing);float length=std::sqrt(dx*dx+1+dz*dz);return std::array<float,3>{-dx/length,1/length,-dz/length};};
 for(unsigned r0=0;r0+1<t.rows;r0+=d.chunk)for(unsigned c0=0;c0+1<t.columns;c0+=d.chunk){
  const unsigned r1=std::min(r0+d.chunk,t.rows-1),c1=std::min(c0+d.chunk,t.columns-1),width=c1-c0+1;AssetMesh mesh;mesh.name="terrain "+std::to_string(r0)+","+std::to_string(c0);
  for(unsigned r=r0;r<=r1;++r)for(unsigned c=c0;c<=c1;++c){AssetVertex v;v.position={x0+float(r)*rowSpacing,t.Sample(r,c),z0+float(c)*columnSpacing};v.normal=normal(r,c);v.uv={float(r)/float(t.rows-1),float(t.columns-1-c)/float(t.columns-1)};mesh.vertices.push_back(v);}
  // Diagonal (r,c)-(r+1,c+1), the PhysX heightfield split with the tessellation flag set.
  for(unsigned r=r0;r<r1;++r)for(unsigned c=c0;c<c1;++c){std::uint32_t a=(r-r0)*width+(c-c0),b=a+width,cc=a+1,dd=b+1;mesh.indices.insert(mesh.indices.end(),{a,cc,dd,a,dd,b});}
  AssetObject object;object.name=mesh.name;object.mesh=std::uint32_t(model.meshes.size());model.meshes.push_back(std::move(mesh));model.objects.push_back(object);
 }
 Need(model.objects.size()<=65536,"too many chunks; raise chunk");
 return model;
}
}
