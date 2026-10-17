#include "FluidSimulation.h"
#include "NvFlowLoader.h"
#include "Engine/fluid/flow/FlowD3D12Api.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace e999 {
namespace {
std::string loaderMessage;
void LoaderError(const char* text,void*){loaderMessage=text?text:"unknown error";}
void FlowLog(NvFlowLogLevel level,const char* format,...){
 if(level==eNvFlowLogLevel_info)return;
 char text[512];va_list args;va_start(args,format);std::vsnprintf(text,sizeof(text),format,args);va_end(args);
 std::fprintf(stderr,"%s %s\n",level==eNvFlowLogLevel_error?"[Flow error]":"[Flow warning]",text);
}
NvFlowFloat4x4 ToFlow(const DirectX::XMFLOAT4X4& m){NvFlowFloat4x4 r{};static_assert(sizeof(r)==sizeof(m),"matrix layout");std::memcpy(&r,&m,sizeof(r));return r;}
}

struct FluidSimulation::Impl {
 NvFlowLoader loader{};
 PFN_NvFlowD3D12CreateDeviceExternal createExternal=nullptr;
 PFN_NvFlowD3D12FlushToCommandList flushToList=nullptr;
 PFN_NvFlowD3D12Submitted submitted=nullptr;
 PFN_NvFlowD3D12RegisterTexture registerTexture=nullptr;
 NvFlowDeviceManager* manager=nullptr;NvFlowDevice* device=nullptr;NvFlowDeviceQueue* queue=nullptr;
 NvFlowContextInterface ci{};NvFlowContext* context=nullptr;
 NvFlowGridDesc gridDesc=NvFlowGridDesc_default;NvFlowGrid* grid=nullptr;
 NvFlowGridParamsNamed* paramsNamed=nullptr;NvFlowGridParams* params=nullptr;
 // Parameter database snapshot handed to Flow every frame.
 NvFlowGridSimulateLayerParams simulate=NvFlowGridSimulateLayerParams_default;
 NvFlowGridOffscreenLayerParams offscreen=NvFlowGridOffscreenLayerParams_default;
 NvFlowGridRenderLayerParams render=NvFlowGridRenderLayerParams_default;
 std::vector<NvFlowGridEmitterSphereParams> spheres;std::vector<NvFlowGridEmitterSphereParams*> spherePointers;
 NvFlowGridSimulateLayerParams* pSimulate=&simulate;NvFlowGridOffscreenLayerParams* pOffscreen=&offscreen;NvFlowGridRenderLayerParams* pRender=&render;
 NvFlowDatabaseTypeSnapshot types[4]{};NvFlowUint64 version=1;
 std::map<std::string,FluidEmitterSettings> emitters;float cellSize=.01f;bool resetPending=false;
 // Stable Flow instance IDs per emitter name. Flow keeps an instance it stops receiving, so removed
 // emitters stay in the snapshot, disabled.
 std::map<std::string,NvFlowUint64> luids;NvFlowUint64 nextLuid=16;
 DirectX::XMFLOAT4X4 view{},projection{};float deltaTime=0;double time=0;
 // Host textures registered with Flow, re-registered when the renderer recreates them.
 struct Registered{ID3D12Resource* resource=nullptr;NvFlowTexture* texture=nullptr;unsigned width=0,height=0;};
 Registered color,depth;bool recorded=false;

 NvFlowTexture* Host(Registered& slot,ID3D12Resource* resource,D3D12_RESOURCE_STATES state,NvFlowFormat format,NvFlowTextureUsageFlags usage){
  const auto desc=resource->GetDesc();
  if(slot.resource==resource&&slot.width==desc.Width&&slot.height==desc.Height)return slot.texture;
  if(slot.texture)ci.destroyTexture(context,slot.texture);
  NvFlowTextureDesc flowDesc{};flowDesc.textureType=eNvFlowTextureType_2d;flowDesc.usageFlags=usage;flowDesc.format=format;
  flowDesc.width=unsigned(desc.Width);flowDesc.height=desc.Height;flowDesc.depth=1;flowDesc.mipLevels=1;
  slot.texture=registerTexture(context,resource,&flowDesc,int(state));slot.resource=resource;slot.width=unsigned(desc.Width);slot.height=desc.Height;
  return slot.texture;
 }
};

bool FluidSimulation::Available(std::string* reason){
 HMODULE core=LoadLibraryW(L"nvflow.dll");HMODULE ext=core?LoadLibraryW(L"nvflowext.dll"):nullptr;
 const bool ok=ext&&GetProcAddress(ext,"NvFlowD3D12CreateDeviceExternal")&&GetProcAddress(ext,"NvFlowD3D12FlushToCommandList");
 if(!ok&&reason)*reason=!core?"nvflow.dll not found":!ext?"nvflowext.dll not found":"nvflowext.dll has no D3D12 backend";
 if(ext)FreeLibrary(ext);if(core)FreeLibrary(core);return ok;
}

FluidSimulation::FluidSimulation(ID3D12Device* device,ID3D12CommandQueue* queue):m(new Impl){
 auto& s=*m;loaderMessage.clear();
 NvFlowLoaderInitDeviceAPI(&s.loader,LoaderError,nullptr,eNvFlowContextApi_d3d12);
 if(!s.loader.module_nvflow||!s.loader.module_nvflowext)throw std::runtime_error("NVIDIA Flow libraries failed to load: "+loaderMessage);
 s.createExternal=reinterpret_cast<PFN_NvFlowD3D12CreateDeviceExternal>(NvFlowGetProcAddress(s.loader.module_nvflowext,"NvFlowD3D12CreateDeviceExternal"));
 s.flushToList=reinterpret_cast<PFN_NvFlowD3D12FlushToCommandList>(NvFlowGetProcAddress(s.loader.module_nvflowext,"NvFlowD3D12FlushToCommandList"));
 s.submitted=reinterpret_cast<PFN_NvFlowD3D12Submitted>(NvFlowGetProcAddress(s.loader.module_nvflowext,"NvFlowD3D12Submitted"));
 s.registerTexture=reinterpret_cast<PFN_NvFlowD3D12RegisterTexture>(NvFlowGetProcAddress(s.loader.module_nvflowext,"NvFlowD3D12RegisterTexture"));
 if(!s.createExternal||!s.flushToList||!s.submitted||!s.registerTexture||!s.loader.deviceInterface.createDeviceManager){NvFlowLoaderDestroy(&s.loader);throw std::runtime_error("nvflowext.dll has no Engine999 D3D12 backend.");}
 auto& di=s.loader.deviceInterface;
 s.manager=di.createDeviceManager(NV_FLOW_FALSE,nullptr,0);
 NvFlowDeviceDesc desc{};desc.logPrint=FlowLog;
 s.device=s.createExternal(s.manager,device,queue,&desc);
 if(!s.device){di.destroyDeviceManager(s.manager);NvFlowLoaderDestroy(&s.loader);throw std::runtime_error("NVIDIA Flow D3D12 device creation failed.");}
 s.queue=di.getDeviceQueue(s.device);NvFlowContextInterface_duplicate(&s.ci,di.getContextInterface(s.queue));s.context=di.getContext(s.queue);
 s.grid=s.loader.gridInterface.createGrid(&s.ci,s.context,s.loader.opList_orig,s.loader.extOpList_orig,&s.gridDesc);
 s.paramsNamed=s.loader.gridParamsInterface.createGridParamsNamed("e999Fluid");
 s.params=s.loader.gridParamsInterface.mapGridParamsNamed(s.paramsNamed);
 if(!s.grid||!s.params){Release(s);throw std::runtime_error("NVIDIA Flow grid creation failed.");}
 // Engine world is y up (Flow's defaults assume z up): gravity, and with it buoyancy, along y.
 s.simulate.luid=1;s.simulate.advection.gravity={0.f,-100.f,0.f};s.simulate.densityCellSize=s.cellSize*FlowUnitsPerMetre;
 // Flow's fire colormap (dark smoke -> orange -> bright yellow flame, HDR) instead of the grey smoke one;
 // colour scale 1 as in Flow's editor: tone mapping and exposure handle the HDR range.
 s.offscreen.colormap.rgbaPoints=NvFlowRayMarchColormapParams_default_rgbaPoints_fire;s.offscreen.colormap.colorScale=1.f;
 s.offscreen.luid=2;s.render.luid=3;
}

FluidSimulation::~FluidSimulation(){if(m)Release(*m);}

void FluidSimulation::Release(Impl& s){
 auto& di=s.loader.deviceInterface;
 if(s.queue)di.waitIdle(s.queue);
 if(s.color.texture)s.ci.destroyTexture(s.context,s.color.texture);
 if(s.depth.texture)s.ci.destroyTexture(s.context,s.depth.texture);
 s.color={};s.depth={};
 if(s.paramsNamed)s.loader.gridParamsInterface.destroyGridParamsNamed(s.paramsNamed);
 if(s.grid)s.loader.gridInterface.destroyGrid(s.context,s.grid);
 if(s.device)di.destroyDevice(s.manager,s.device);
 if(s.manager)di.destroyDeviceManager(s.manager);
 if(s.loader.module_nvflow||s.loader.module_nvflowext)NvFlowLoaderDestroy(&s.loader);s.loader={};s.queue=nullptr;s.device=nullptr;s.manager=nullptr;s.grid=nullptr;s.paramsNamed=nullptr;
}

void FluidSimulation::SetEmitters(const std::map<std::string,FluidEmitterSettings>& emitters){
 if(emitters.size()>FluidEmitterSettings::MaxEmitters)throw std::runtime_error("At most 32 fluid emitters.");
 for(auto& pair:emitters)if(!pair.second.Valid())throw std::runtime_error("Invalid fluid emitter: "+pair.first);
 m->emitters=emitters;
}
void FluidSimulation::SetCellSize(float metres){
 if(!std::isfinite(metres)||metres<MinCellSize||metres>MaxCellSize)throw std::runtime_error("fluid_cell_size must be 0.002..0.1 m");
 if(metres!=m->cellSize){m->cellSize=metres;m->resetPending=true;} // a new cell size starts a new simulation
}
float FluidSimulation::CellSize()const{return m->cellSize;}
void FluidSimulation::Reset(){m->resetPending=true;}
void FluidSimulation::SetFrame(const DirectX::XMFLOAT4X4& view,const DirectX::XMFLOAT4X4& projection,float deltaTime){m->view=view;m->projection=projection;m->deltaTime=std::clamp(deltaTime,0.f,.1f);}
bool FluidSimulation::RecordedThisFrame()const{return m->recorded;}
unsigned FluidSimulation::ActiveBlocks()const{return m->grid?unsigned(m->loader.gridInterface.getActiveBlockCount(m->grid)):0;}
unsigned FluidSimulation::EmitterCount()const{return unsigned(m->emitters.size());}

void FluidSimulation::Record(ID3D12GraphicsCommandList* list,const FluidPassTarget& target){
 auto& s=*m;if(!target.color||!target.depth||!target.width||!target.height)return;
 const NvFlowBool32 forceClear=s.resetPending?NV_FLOW_TRUE:NV_FLOW_FALSE;s.resetPending=false; // Flow clears all channels this frame
 const float scale=FlowUnitsPerMetre;
 s.simulate.densityCellSize=s.cellSize*scale;
 s.spheres.clear();s.spherePointers.clear();
 for(auto& pair:s.emitters)if(!s.luids.count(pair.first))s.luids[pair.first]=s.nextLuid++;
 for(auto& known:s.luids){auto found=s.emitters.find(known.first);NvFlowGridEmitterSphereParams p=NvFlowEmitterSphereParams_default;p.luid=known.second;
  if(found==s.emitters.end()){p.enabled=NV_FLOW_FALSE;s.spheres.push_back(p);continue;}const auto& e=found->second;
  p.enabled=e.enabled?NV_FLOW_TRUE:NV_FLOW_FALSE;p.position={e.position[0]*scale,e.position[1]*scale,e.position[2]*scale};
  p.radius=e.radius*scale;p.radiusIsWorldSpace=NV_FLOW_TRUE;p.velocity={e.velocity[0]*scale,e.velocity[1]*scale,e.velocity[2]*scale};
  p.temperature=e.temperature;p.fuel=e.fuel;p.smoke=e.smoke;
  p.coupleRateVelocity=e.rate;p.coupleRateTemperature=e.rate;p.coupleRateFuel=e.rate;p.coupleRateSmoke=e.smoke>0?e.rate:0.f;
  s.spheres.push_back(p);}
 for(auto& p:s.spheres)s.spherePointers.push_back(&p);
 ++s.version;
 s.types[0]={s.version,&NvFlowGridSimulateLayerParams_NvFlowReflectDataType,(NvFlowUint8**)&s.pSimulate,1};
 s.types[1]={s.version,&NvFlowGridEmitterSphereParams_NvFlowReflectDataType,(NvFlowUint8**)s.spherePointers.data(),NvFlowUint64(s.spherePointers.size())};
 s.types[2]={s.version,&NvFlowGridOffscreenLayerParams_NvFlowReflectDataType,(NvFlowUint8**)&s.pOffscreen,1};
 s.types[3]={s.version,&NvFlowGridRenderLayerParams_NvFlowReflectDataType,(NvFlowUint8**)&s.pRender,1};
 s.time+=s.deltaTime;
 NvFlowDatabaseSnapshot snapshot{s.version,s.types,4};
 NvFlowGridParamsDescSnapshot descSnapshot{snapshot,s.time,s.deltaTime,NV_FLOW_FALSE,nullptr,0u};
 s.loader.gridParamsInterface.commitParams(s.params,&descSnapshot);

 NvFlowTexture* colorTexture=s.Host(s.color,target.color,target.colorState,eNvFlowFormat_r16g16b16a16_float,eNvFlowTextureUsage_texture|eNvFlowTextureUsage_textureCopyDst);
 NvFlowTexture* depthTexture=s.Host(s.depth,target.depth,target.depthState,eNvFlowFormat_r32_float,eNvFlowTextureUsage_texture);
 NvFlowGridParamsSnapshot* paramsSnapshot=s.loader.gridParamsInterface.getParamsSnapshot(s.params,s.time,0llu);
 NvFlowGridParamsDesc desc{};
 if(colorTexture&&depthTexture&&s.loader.gridParamsInterface.mapParamsDesc(s.params,paramsSnapshot,&desc)){
  s.loader.gridInterface.simulate(s.context,s.grid,&desc,forceClear);
  s.loader.gridInterface.offscreen(s.context,s.grid,&desc);
  // Flow's camera is in its own units: p_flow * (1/scale) = p_engine, then the engine view.
  DirectX::XMFLOAT4X4 flowView;DirectX::XMStoreFloat4x4(&flowView,DirectX::XMMatrixScaling(1/scale,1/scale,1/scale)*DirectX::XMLoadFloat4x4(&s.view));
  const NvFlowFloat4x4 view=ToFlow(flowView),projection=ToFlow(s.projection);
  NvFlowTextureTransient* colorIn=s.ci.registerTextureAsTransient(s.context,colorTexture);
  NvFlowTextureTransient* depthIn=s.ci.registerTextureAsTransient(s.context,depthTexture);
  NvFlowTextureTransient* colorOut=colorIn;
  s.loader.gridInterface.render(s.context,s.grid,&desc,&view,&projection,&projection,target.width,target.height,
   target.depthWidth?target.depthWidth:target.width,target.depthHeight?target.depthHeight:target.height,1.f,depthIn,eNvFlowFormat_r16g16b16a16_float,colorIn,&colorOut);
  if(colorOut&&colorOut!=colorIn){
   NvFlowPassCopyTextureParams copy{};copy.extent={target.width,target.height,1};copy.src=colorOut;copy.dst=colorIn;copy.debugLabel="E999FluidComposite";
   s.ci.addPassCopyTexture(s.context,&copy);
  }
  s.loader.gridParamsInterface.unmapParamsDesc(s.params,paramsSnapshot);
 }
 s.flushToList(s.queue,list);s.recorded=true;
}

void FluidSimulation::Submitted(){if(m->recorded){m->submitted(m->queue);m->recorded=false;}}
}
