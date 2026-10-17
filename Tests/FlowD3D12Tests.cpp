// NVIDIA Flow on the Engine999 D3D12 backend. Runs Flow's own standalone scenario (a burning
// sphere emitter: fuel ignites, hot smoke rises along +z) on a D3D12 device with the debug layer,
// reads the smoke grid back through Flow's NanoVDB export and checks that
//  - smoke is produced and its amount grows,
//  - the smoke rises above the emitter (centroid z goes up over time),
//  - the debug layer reports no errors (and GPU-based validation with --gbv, short run).
// Arguments: --frames N (default 120), --gbv.
#define PNANOVDB_C
#define PNANOVDB_ADDRESS_64
#include "NvFlowLoader.h"
#include "FlowD3D12Api.h"
#include "PNanoVDB.h"
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
using Microsoft::WRL::ComPtr;

namespace {
void Check(HRESULT hr,const char* what){if(FAILED(hr))throw std::runtime_error(what);}
void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
int flowErrors=0;
void LogPrint(NvFlowLogLevel level,const char* format,...){
 if(level==eNvFlowLogLevel_info)return;
 char text[512];va_list args;va_start(args,format);std::vsnprintf(text,sizeof(text),format,args);va_end(args);
 std::cerr<<(level==eNvFlowLogLevel_error?"FlowError: ":"FlowWarn: ")<<text<<'\n';if(level==eNvFlowLogLevel_error)++flowErrors;
}
void LoaderError(const char* text,void*){std::cerr<<"Flow library load failed: "<<text<<'\n';}

struct SmokeStats {double mass=0;double centroidZ=0;unsigned leaves=0;};
// Sums the smoke NanoVDB float grid on the CPU (index space scaled by the voxel size).
SmokeStats Measure(const std::vector<std::uint32_t>& words){
 SmokeStats stats;if(words.size()*4<PNANOVDB_GRID_SIZE+PNANOVDB_TREE_SIZE)return stats;
 pnanovdb_buf_t buf=pnanovdb_make_buf(const_cast<std::uint32_t*>(words.data()),words.size());
 pnanovdb_grid_handle_t grid={pnanovdb_address_null()};
 const pnanovdb_grid_type_t type=pnanovdb_grid_get_grid_type(buf,grid);
 if(type!=PNANOVDB_GRID_TYPE_FLOAT)throw std::runtime_error("smoke NanoVDB is not a float grid");
 const double voxel=pnanovdb_grid_get_voxel_size(buf,grid,2);
 pnanovdb_tree_handle_t tree=pnanovdb_grid_get_tree(buf,grid);
 const pnanovdb_uint32_t leafCount=pnanovdb_tree_get_node_count_leaf(buf,tree);
 const pnanovdb_uint64_t leafOffset=pnanovdb_tree_get_node_offset_leaf(buf,tree);
 const pnanovdb_uint32_t leafSize=pnanovdb_grid_type_constants[type].leaf_size;
 double weightedZ=0;
 for(pnanovdb_uint32_t l=0;l<leafCount;++l){
  pnanovdb_leaf_handle_t leaf={pnanovdb_address_offset64(tree.address,leafOffset+pnanovdb_uint64_t(l)*leafSize)};
  const pnanovdb_coord_t origin=pnanovdb_leaf_get_bbox_min(buf,leaf);
  for(pnanovdb_uint32_t n=0;n<512;++n){
   const float v=pnanovdb_read_float(buf,pnanovdb_leaf_get_table_address(type,buf,leaf,n));
   if(!(v>0.f)||!std::isfinite(v))continue;
   const double z=(origin.z+int(n&7u)+.5)*voxel;stats.mass+=v;weightedZ+=v*z;
  }
 }
 stats.leaves=leafCount;stats.centroidZ=stats.mass>0?weightedZ/stats.mass:0;return stats;
}
}

int main(int argc,char** argv){try{
 std::cout.setf(std::ios::unitbuf);
 unsigned frames=120;bool gbv=false;
 for(int k=1;k<argc;++k){const std::string a=argv[k];if(a=="--frames"&&k+1<argc)frames=unsigned(std::stoul(argv[++k]));else if(a=="--gbv")gbv=true;}

 ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"D3D12 debug layer unavailable");debug->EnableDebugLayer();
 if(gbv){ComPtr<ID3D12Debug1> debug1;if(SUCCEEDED(debug.As(&debug1)))debug1->SetEnableGPUBasedValidation(TRUE);}
 ComPtr<IDXGIFactory4> factory;Check(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"DXGI factory");
 ComPtr<IDXGIAdapter1> adapter;ComPtr<ID3D12Device> device;
 for(UINT i=0;factory->EnumAdapters1(i,&adapter)!=DXGI_ERROR_NOT_FOUND;++i){DXGI_ADAPTER_DESC1 d{};adapter->GetDesc1(&d);if(d.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)continue;if(SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device))))break;}
 Need(device!=nullptr,"no D3D12 hardware device");
 ComPtr<ID3D12InfoQueue> messages;Check(device.As(&messages),"info queue");
 D3D12_COMMAND_QUEUE_DESC queueDesc{};queueDesc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;ComPtr<ID3D12CommandQueue> queue;Check(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue)),"queue");

 NvFlowLoader loader{};NvFlowLoaderInitDeviceAPI(&loader,LoaderError,nullptr,eNvFlowContextApi_d3d12);
 Need(loader.module_nvflow&&loader.module_nvflowext,"nvflow.dll / nvflowext.dll did not load");
 Need(loader.deviceInterface.createDeviceManager!=nullptr,"nvflowext has no D3D12 device interface");
 auto createExternal=reinterpret_cast<PFN_NvFlowD3D12CreateDeviceExternal>(NvFlowGetProcAddress(loader.module_nvflowext,"NvFlowD3D12CreateDeviceExternal"));
 Need(createExternal!=nullptr,"NvFlowD3D12CreateDeviceExternal is not exported");
 NvFlowDeviceInterface& deviceInterface=loader.deviceInterface;
 NvFlowDeviceManager* manager=deviceInterface.createDeviceManager(NV_FLOW_FALSE,nullptr,0);
 NvFlowDeviceDesc deviceDesc{};deviceDesc.logPrint=LogPrint;
 NvFlowDevice* flowDevice=createExternal(manager,device.Get(),queue.Get(),&deviceDesc);Need(flowDevice!=nullptr,"Flow D3D12 device creation failed");
 NvFlowDeviceQueue* flowQueue=deviceInterface.getDeviceQueue(flowDevice);
 NvFlowContextInterface contextInterface{};NvFlowContextInterface_duplicate(&contextInterface,deviceInterface.getContextInterface(flowQueue));
 NvFlowContext* context=deviceInterface.getContext(flowQueue);
 NvFlowContextConfig config{};contextInterface.getContextConfig(context,&config);Need(config.api==eNvFlowContextApi_d3d12,"context does not report D3D12");

 NvFlowGridDesc gridDesc=NvFlowGridDesc_default;
 NvFlowGrid* grid=loader.gridInterface.createGrid(&contextInterface,context,loader.opList_orig,loader.extOpList_orig,&gridDesc);Need(grid!=nullptr,"createGrid failed");
 NvFlowGridParamsNamed* paramsNamed=loader.gridParamsInterface.createGridParamsNamed("e999FlowTest");
 NvFlowGridParams* params=loader.gridParamsInterface.mapGridParamsNamed(paramsNamed);

 // Flow's standalone test scene: default simulate layer + burning sphere emitter, NanoVDB readback.
 static NvFlowGridSimulateLayerParams simulate=NvFlowGridSimulateLayerParams_default;
 static NvFlowGridEmitterSphereParams sphere=NvFlowEmitterSphereParams_default;
 static NvFlowGridOffscreenLayerParams offscreen=NvFlowGridOffscreenLayerParams_default;
 static NvFlowGridRenderLayerParams render=NvFlowGridRenderLayerParams_default;
 simulate.nanoVdbExport.enabled=NV_FLOW_TRUE;simulate.nanoVdbExport.readbackEnabled=NV_FLOW_TRUE;
 static NvFlowGridSimulateLayerParams* pSimulate=&simulate;static NvFlowGridEmitterSphereParams* pSphere=&sphere;
 static NvFlowGridOffscreenLayerParams* pOffscreen=&offscreen;static NvFlowGridRenderLayerParams* pRender=&render;
 static NvFlowDatabaseTypeSnapshot types[4]={
  {1,&NvFlowGridSimulateLayerParams_NvFlowReflectDataType,(NvFlowUint8**)&pSimulate,1},
  {1,&NvFlowGridEmitterSphereParams_NvFlowReflectDataType,(NvFlowUint8**)&pSphere,1},
  {1,&NvFlowGridOffscreenLayerParams_NvFlowReflectDataType,(NvFlowUint8**)&pOffscreen,1},
  {1,&NvFlowGridRenderLayerParams_NvFlowReflectDataType,(NvFlowUint8**)&pRender,1}};
 static NvFlowDatabaseSnapshot snapshot={1,types,4};
 static NvFlowGridParamsDescSnapshot descSnapshot={snapshot,0.0,1.f/60.f,NV_FLOW_FALSE,nullptr,0u};

 NvFlowGridParamsNamed* simNamed=loader.gridParamsInterface.createGridParamsNamed("e999FlowTest");
 NvFlowGridParams* simParams=loader.gridParamsInterface.mapGridParamsNamed(simNamed);
 SmokeStats early,late;std::vector<std::uint32_t> words;NvFlowUint64 lastReadbackSize=0;
 for(unsigned frame=0;frame<frames;++frame){
  loader.gridParamsInterface.commitParams(params,&descSnapshot);
  NvFlowGridParamsDesc gridParamsDesc{};
  NvFlowGridParamsSnapshot* paramsSnapshot=loader.gridParamsInterface.getParamsSnapshot(simParams,double(frame),0llu);
  NvFlowGridRenderData renderData{};
  if(loader.gridParamsInterface.mapParamsDesc(simParams,paramsSnapshot,&gridParamsDesc)){
   loader.gridInterface.simulate(context,grid,&gridParamsDesc,NV_FLOW_FALSE);
   loader.gridInterface.getRenderData(context,grid,&renderData);
   loader.gridParamsInterface.unmapParamsDesc(simParams,paramsSnapshot);
  }
  NvFlowUint64 flushed=0;Need(deviceInterface.flush(flowQueue,&flushed,nullptr,nullptr)==0,"device removed during Flow frame");
  deviceInterface.waitForFrame(flowQueue,flushed);
  const NvFlowUint64 completed=contextInterface.getLastFrameCompleted(context);
  for(NvFlowUint64 r=renderData.nanoVdb.readbackCount;r-->0;){
   const auto& readback=renderData.nanoVdb.readbacks[r];
   if(completed<readback.globalFrameCompleted||!readback.smokeNanoVdbReadback)continue;
   lastReadbackSize=readback.smokeNanoVdbReadbackSize;words.assign(size_t((lastReadbackSize+3)/4),0u);std::memcpy(words.data(),readback.smokeNanoVdbReadback,size_t(lastReadbackSize));
   break;
  }
  if(frame==frames/3)early=Measure(words);
 }
 late=Measure(words);
 std::cout<<"smoke NanoVDB "<<lastReadbackSize<<" bytes; frame "<<frames/3<<": mass "<<early.mass<<" z "<<early.centroidZ<<" leaves "<<early.leaves
          <<"; frame "<<frames<<": mass "<<late.mass<<" z "<<late.centroidZ<<" leaves "<<late.leaves<<'\n';

 loader.gridParamsInterface.destroyGridParamsNamed(simNamed);
 loader.gridParamsInterface.destroyGridParamsNamed(paramsNamed);
 deviceInterface.waitIdle(flowQueue);
 loader.gridInterface.destroyGrid(context,grid);
 deviceInterface.destroyDevice(manager,flowDevice);
 deviceInterface.destroyDeviceManager(manager);
 NvFlowLoaderDestroy(&loader);

 std::string firstError;unsigned errors=0;
 for(UINT64 k=0;k<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++k){SIZE_T bytes=0;messages->GetMessage(k,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* m=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(k,m,&bytes),"GetMessage");
  if(m->Severity<=D3D12_MESSAGE_SEVERITY_ERROR){if(!errors)firstError=m->pDescription;++errors;}}
 if(errors)throw std::runtime_error(std::to_string(errors)+" D3D12 debug layer errors, first: "+firstError);
 Need(flowErrors==0,"Flow reported errors");
 Need(late.mass>1.0,"no smoke was produced");
 Need(late.mass>early.mass,"smoke amount did not grow");
 Need(late.centroidZ>early.centroidZ&&late.centroidZ>0,"smoke did not rise along +z");
 std::cout<<"NVIDIA Flow simulates on the D3D12 backend (debug layer"<<(gbv?" + GPU-based validation":"")<<") passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
