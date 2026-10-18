// GPU compatibility report for testing on other graphics cards (Pascal / Turing / Ampere / Blackwell,
// AMD, Intel). Creates the engine device exactly as a game does (high-performance adapter, DLSS
// requested) and records what this GPU/driver supports: D3D12 caps, NVIDIA extensions, DLSS
// features, PhysX GPU or CPU, NVIDIA Flow, the standalone RT renderer and the Neural Shading
// preview. Writes JSON (argument 1, default stdout). Tools/GpuCompatibility.ps1 uses it to choose
// which tests apply to the installed GPU. Never fails on a missing feature; exit 1 only if no
// D3D12 device can be created at all.
#include "Engine/renderer/D3D12/D3D12Device.h"
#include "Engine/renderer/D3D12/D3D12Dlss.h"
#include "Engine/renderer/D3D12/D3D12Lss.h"
#include "Engine/renderer/D3D12/D3D12MegaGeometry.h"
#include "Engine/renderer/D3D12/D3D12Omm.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12Ser.h"
#include "Engine/fluid/FluidSimulation.h"
#include "Engine/physics/PhysicsWorld.h"
#include "Engine/authoring/AuthoringSession.h"
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;

static std::string Escape(const std::string& text){std::string out;for(char c:text){if(c=='"'||c=='\\'){out+='\\';out+=c;}else if(static_cast<unsigned char>(c)<0x20)out+=' ';else out+=c;}return out;}
struct Json{
 std::ostringstream body;bool first=true;
 void Key(const char* name){body<<(first?"\n  ":",\n  ")<<'"'<<name<<"\": ";first=false;}
 void Add(const char* name,const std::string& value){Key(name);body<<'"'<<Escape(value)<<'"';}
 void Add(const char* name,const char* value){Add(name,std::string(value));}
 void Add(const char* name,bool value){Key(name);body<<(value?"true":"false");}
 void Add(const char* name,long long value){Key(name);body<<value;}
 std::string Text()const{return "{"+body.str()+"\n}\n";}
};
static std::string Narrow(const wchar_t* text){char buffer[512]{};WideCharToMultiByte(CP_UTF8,0,text,-1,buffer,sizeof(buffer),nullptr,nullptr);return buffer;}
template<class F> static void Probe(Json& json,const char* ok,const char* reason,F&& f){
 try{f();json.Add(ok,true);json.Add(reason,"");}catch(const std::exception& error){json.Add(ok,false);json.Add(reason,error.what());}
}

int wmain(int argc,wchar_t** argv){
 std::cout.setf(std::ios::unitbuf);Json json;
 try{
  D3D12Device device(true);ID3D12Device* d3d=device.GetDevice();
  {
   ComPtr<IDXGIAdapter1> adapter;const LUID luid=d3d->GetAdapterLuid();
   ComPtr<IDXGIFactory4> factory;device.GetFactory()->QueryInterface(IID_PPV_ARGS(&factory));
   if(factory&&SUCCEEDED(factory->EnumAdapterByLuid(luid,IID_PPV_ARGS(&adapter)))){
    DXGI_ADAPTER_DESC1 desc{};adapter->GetDesc1(&desc);
    json.Add("gpu",Narrow(desc.Description));
    const char* vendor=desc.VendorId==0x10DE?"NVIDIA":desc.VendorId==0x1002?"AMD":desc.VendorId==0x8086?"Intel":"other";
    json.Add("vendor",vendor);json.Add("vendorId",(long long)desc.VendorId);json.Add("deviceId",(long long)desc.DeviceId);
    json.Add("videoMemoryMiB",(long long)(desc.DedicatedVideoMemory/(1024*1024)));
    LARGE_INTEGER umd{};
    if(SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice),&umd))){
     const auto v=umd.QuadPart;std::ostringstream text;text<<((v>>48)&0xFFFF)<<'.'<<((v>>32)&0xFFFF)<<'.'<<((v>>16)&0xFFFF)<<'.'<<(v&0xFFFF);json.Add("driver",text.str());
    }
   }
  }
  {
   const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_12_2,D3D_FEATURE_LEVEL_12_1,D3D_FEATURE_LEVEL_12_0,D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
   D3D12_FEATURE_DATA_FEATURE_LEVELS query{_countof(levels),levels};
   if(SUCCEEDED(d3d->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS,&query,sizeof(query)))){std::ostringstream text;text<<std::hex<<int(query.MaxSupportedFeatureLevel);json.Add("featureLevel",text.str());}
   std::string model="none";
   for(int value=0x69;value>=0x60;--value){D3D12_FEATURE_DATA_SHADER_MODEL shader{D3D_SHADER_MODEL(value)};if(SUCCEEDED(d3d->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,&shader,sizeof(shader)))){model=std::to_string(int(shader.HighestShaderModel)>>4)+"."+std::to_string(int(shader.HighestShaderModel)&15);break;}}
   json.Add("shaderModel",model);
   D3D12_FEATURE_DATA_D3D12_OPTIONS1 o1{};if(SUCCEEDED(d3d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1,&o1,sizeof(o1)))){json.Add("waveLanesMin",(long long)o1.WaveLaneCountMin);json.Add("waveLanesMax",(long long)o1.WaveLaneCountMax);}
   D3D12_FEATURE_DATA_D3D12_OPTIONS4 o4{};json.Add("native16Bit",SUCCEEDED(d3d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS4,&o4,sizeof(o4)))&&o4.Native16BitShaderOpsSupported);
   const auto tier=device.GetRaytracingTier();json.Add("dxrTier",tier==D3D12_RAYTRACING_TIER_1_1?"1.1":tier==D3D12_RAYTRACING_TIER_1_0?"1.0":tier==D3D12_RAYTRACING_TIER_NOT_SUPPORTED?"none":"1.2+");
   json.Add("dxr11",tier>=D3D12_RAYTRACING_TIER_1_1);
   D3D12_FEATURE_DATA_D3D12_OPTIONS7 o7{};json.Add("meshShaders",SUCCEEDED(d3d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7,&o7,sizeof(o7)))&&o7.MeshShaderTier!=D3D12_MESH_SHADER_TIER_NOT_SUPPORTED);
  }
  json.Add("ser",D3D12Ser::Supported(d3d));json.Add("omm",D3D12Omm::Supported(d3d));json.Add("lss",D3D12Lss::Supported(d3d));json.Add("megaGeometry",D3D12MegaGeometry::Supported(d3d));
  if(auto* dlss=device.Dlss()){json.Add("dlssAvailable",dlss->Available());json.Add("dlssSuperResolution",dlss->SuperResolutionSupported());json.Add("dlssRayReconstruction",dlss->RayReconstructionSupported());json.Add("dlssFrameGeneration",dlss->GenerationSupported());json.Add("dlssMaxMultiplier",(long long)dlss->MaxMultiplier());json.Add("dlssMessage",dlss->Message());}
  {
   // Same selection as a game: PhysX GPU on the renderer's CUDA device, else CPU dynamics.
   PhysicsWorld physics;const LUID luid=d3d->GetAdapterLuid();physics.SetAdapterLuid((std::uint64_t(std::uint32_t(luid.HighPart))<<32)|luid.LowPart);
   Probe(json,"physicsRuns","physicsReason",[&]{
    AuthoringSession scene;scene.playing=true;AuthoringObject floor;floor.id=1;floor.position={0,-.5f,0};floor.scale={20,1,20};floor.body=BodyType::Static;scene.objects.push_back(floor);
    AuthoringObject cube;cube.id=2;cube.position={0,4,0};cube.body=BodyType::Dynamic;scene.objects.push_back(cube);
    for(int i=0;i<240;++i)physics.Step(scene,1.0/120);
    if(!(scene.objects[1].position[1]>.4f&&scene.objects[1].position[1]<.65f))throw std::runtime_error("falling cube did not come to rest on the floor");
   });
   json.Add("physicsGpu",physics.UsesGpu());
  }
  {
   std::string reason;const bool available=FluidSimulation::Available(&reason);json.Add("flowAvailable",available);json.Add("flowReason",reason);
   if(available)Probe(json,"flowDevice","flowDeviceReason",[&]{FluidSimulation fluid(d3d,device.GetCommandQueue());});
  }
  Probe(json,"rtRenderer","rtReason",[&]{D3D12RtRenderer renderer(device);});
 }catch(const std::exception& error){
  json.Add("device",false);json.Add("deviceReason",error.what());std::cout<<json.Text();return 1;
 }
 try{D3D12Device neural(false,true);json.Add("neuralPreview",neural.NeuralPreview());json.Add("neuralReason",neural.NeuralPreview()?std::string():neural.NeuralMessage());}
 catch(const std::exception& error){json.Add("neuralPreview",false);json.Add("neuralReason",error.what());}
 json.Add("device",true);
 const auto text=json.Text();
 if(argc>1){std::ofstream file(argv[1],std::ios::binary);file<<text;if(!file){std::cerr<<"Cannot write report\n";return 1;}}
 std::cout<<text;return 0;
}
