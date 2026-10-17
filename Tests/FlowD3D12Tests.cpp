// NVIDIA Flow on the Engine999 D3D12 backend. Runs Flow's own standalone scenario (a burning
// sphere emitter: fuel ignites, hot smoke rises along +z) on a D3D12 device with the debug layer,
// reads the smoke grid back through Flow's NanoVDB export and checks that
//  - smoke is produced and its amount grows,
//  - the smoke rises above the emitter (centroid z goes up over time),
//  - the debug layer reports no errors (and GPU-based validation with --gbv, short run).
// The last frame also runs Flow's offscreen + ray-march render into a cleared scene colour with
// the Flow editor's default camera and checks that the smoke shows up in the image.
// Arguments: --frames N (default 120), --gbv, --dump image.bmp.
#define PNANOVDB_C
#define PNANOVDB_ADDRESS_64
#include "NvFlowLoader.h"
#include "FlowD3D12Api.h"
#include "PNanoVDB.h"
#include "Camera.h"
#include <DirectXPackedVector.h>
#include <fstream>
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

constexpr NvFlowUint renderWidth=256,renderHeight=192;
// Fills a 2D texture through an upload buffer (row pitch is 256-byte aligned for D3D12 copies).
void UploadTexture(NvFlowContextInterface& ci,NvFlowContext* context,NvFlowTextureTransient* texture,const void* texel,NvFlowUint texelBytes){
 const NvFlowUint pitch=renderWidth*texelBytes;NvFlowBufferDesc desc{};desc.usageFlags=eNvFlowBufferUsage_bufferCopySrc;desc.format=eNvFlowFormat_unknown;desc.structureStride=4;desc.sizeInBytes=NvFlowUint64(pitch)*renderHeight;
 NvFlowBuffer* buffer=ci.createBuffer(context,eNvFlowMemoryType_upload,&desc);auto* bytes=static_cast<unsigned char*>(ci.mapBuffer(context,buffer));
 for(NvFlowUint i=0;i<renderWidth*renderHeight;++i)std::memcpy(bytes+size_t(i)*texelBytes,texel,texelBytes);ci.unmapBuffer(context,buffer);
 NvFlowPassCopyBufferToTextureParams copy{};copy.bufferRowPitch=pitch;copy.bufferDepthPitch=pitch*renderHeight;copy.textureExtent={renderWidth,renderHeight,1};
 copy.src=ci.registerBufferAsTransient(context,buffer);copy.dst=texture;copy.debugLabel="TestUpload";ci.addPassCopyBufferToTexture(context,&copy);
 ci.destroyBuffer(context,buffer); // released once this frame completes
}
void WriteBmp(const std::string& path,const std::vector<float>& rgba){
 std::ofstream out(path,std::ios::binary);const std::uint32_t row=renderWidth*3,size=54+row*renderHeight;unsigned char header[54]={'B','M'};
 auto put=[&](int at,std::uint32_t v){for(int k=0;k<4;++k)header[at+k]=unsigned char(v>>(8*k));};put(2,size);put(10,54);put(14,40);put(18,renderWidth);put(22,renderHeight);header[26]=1;header[28]=24;put(34,row*renderHeight);
 out.write(reinterpret_cast<char*>(header),54);
 for(NvFlowUint y=renderHeight;y-->0;)for(NvFlowUint x=0;x<renderWidth;++x)for(int c=2;c>=0;--c){const float v=rgba[(size_t(y)*renderWidth+x)*4+c];out.put(char(unsigned char(std::lround(255*std::pow(std::fmin(std::fmax(v,0.f),1.f),1/2.2f)))));}
}
}

int main(int argc,char** argv){try{
 std::cout.setf(std::ios::unitbuf);
 unsigned frames=120;bool gbv=false;std::string dump;
 for(int k=1;k<argc;++k){const std::string a=argv[k];if(a=="--frames"&&k+1<argc)frames=unsigned(std::stoul(argv[++k]));else if(a=="--gbv")gbv=true;else if(a=="--dump"&&k+1<argc)dump=argv[++k];}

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
 NvFlowCamera* camera=NvFlowCameraCreate(int(renderWidth),int(renderHeight));
 NvFlowFloat4x4 view{},projection{};NvFlowCameraGetView(camera,&view);NvFlowCameraGetProjection(camera,&projection,float(renderWidth),float(renderHeight));NvFlowCameraDestroy(camera);
 NvFlowBufferDesc readbackDesc{};readbackDesc.usageFlags=eNvFlowBufferUsage_bufferCopyDst;readbackDesc.structureStride=4;readbackDesc.sizeInBytes=NvFlowUint64(renderWidth)*renderHeight*8;
 NvFlowBuffer* imageReadback=nullptr;bool rendered=false;

 SmokeStats early,late;std::vector<std::uint32_t> words;NvFlowUint64 lastReadbackSize=0;
 for(unsigned frame=0;frame<frames;++frame){
  loader.gridParamsInterface.commitParams(params,&descSnapshot);
  NvFlowGridParamsDesc gridParamsDesc{};
  NvFlowGridParamsSnapshot* paramsSnapshot=loader.gridParamsInterface.getParamsSnapshot(simParams,double(frame),0llu);
  NvFlowGridRenderData renderData{};
  if(loader.gridParamsInterface.mapParamsDesc(simParams,paramsSnapshot,&gridParamsDesc)){
   loader.gridInterface.simulate(context,grid,&gridParamsDesc,NV_FLOW_FALSE);
   loader.gridInterface.getRenderData(context,grid,&renderData);
   if(frame+1==frames){
    // reverse-Z depth cleared to far (0), scene colour to opaque dark blue
    NvFlowTextureDesc texDesc{};texDesc.textureType=eNvFlowTextureType_2d;texDesc.usageFlags=eNvFlowTextureUsage_rwTexture|eNvFlowTextureUsage_texture|eNvFlowTextureUsage_textureCopyDst|eNvFlowTextureUsage_textureCopySrc;
    texDesc.width=renderWidth;texDesc.height=renderHeight;texDesc.depth=1;texDesc.mipLevels=1;
    texDesc.format=eNvFlowFormat_r16g16b16a16_float;NvFlowTextureTransient* color=contextInterface.getTextureTransient(context,&texDesc);
    texDesc.format=eNvFlowFormat_r32_float;NvFlowTextureTransient* depth=contextInterface.getTextureTransient(context,&texDesc);
    using DirectX::PackedVector::XMConvertFloatToHalf;
    const DirectX::PackedVector::HALF background[4]={XMConvertFloatToHalf(.02f),XMConvertFloatToHalf(.03f),XMConvertFloatToHalf(.08f),XMConvertFloatToHalf(1.f)};const float farDepth=0.f;
    UploadTexture(contextInterface,context,color,background,8);UploadTexture(contextInterface,context,depth,&farDepth,4);
    loader.gridInterface.offscreen(context,grid,&gridParamsDesc);
    NvFlowTextureTransient* colorOut=color;
    loader.gridInterface.render(context,grid,&gridParamsDesc,&view,&projection,&projection,renderWidth,renderHeight,renderWidth,renderHeight,1.f,depth,eNvFlowFormat_r16g16b16a16_float,color,&colorOut);
    imageReadback=contextInterface.createBuffer(context,eNvFlowMemoryType_readback,&readbackDesc);
    NvFlowPassCopyTextureToBufferParams copy{};copy.bufferRowPitch=renderWidth*8;copy.bufferDepthPitch=renderWidth*8*renderHeight;copy.textureExtent={renderWidth,renderHeight,1};
    copy.src=colorOut;copy.dst=contextInterface.registerBufferAsTransient(context,imageReadback);copy.debugLabel="TestReadback";contextInterface.addPassCopyTextureToBuffer(context,&copy);
    rendered=true;
   }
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

 // ray-marched image: count pixels that differ from the cleared background
 Need(rendered&&imageReadback,"render frame did not run");
 std::vector<float> rgba(size_t(renderWidth)*renderHeight*4);unsigned changed=0,invalid=0;
 {
  const auto* halfs=static_cast<const DirectX::PackedVector::HALF*>(contextInterface.mapBuffer(context,imageReadback));
  for(size_t i=0;i<rgba.size();++i)rgba[i]=DirectX::PackedVector::XMConvertHalfToFloat(halfs[i]);
  contextInterface.unmapBuffer(context,imageReadback);contextInterface.destroyBuffer(context,imageReadback);
  const float background[3]={.02f,.03f,.08f};
  for(size_t p=0;p<size_t(renderWidth)*renderHeight;++p){float diff=0;for(int c=0;c<3;++c){const float v=rgba[p*4+c];if(!std::isfinite(v))++invalid;diff+=std::fabs(v-background[c]);}if(diff>.05f)++changed;}
 }
 const double coverage=double(changed)/(double(renderWidth)*renderHeight);
 std::cout<<"ray-marched image: "<<changed<<" of "<<renderWidth*renderHeight<<" pixels show smoke/fire ("<<coverage*100<<"%), "<<invalid<<" non-finite\n";
 if(!dump.empty())WriteBmp(dump,rgba);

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
 Need(invalid==0,"ray-marched image has non-finite pixels");
 Need(coverage>.001&&coverage<.95,"ray-marched smoke is missing from the image (or covers all of it)");
 std::cout<<"NVIDIA Flow simulates on the D3D12 backend (debug layer"<<(gbv?" + GPU-based validation":"")<<") passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
