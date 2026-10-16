// Diagnostic: time / memory of the first ReSTIR PT frame (PSO creation) under GPU-based
// validation with a given shader patch mode: guarded (default) | unguarded | none; "debug" = debug
// layer without GPU validation, "off" = no debug layer (what players run).
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/world/Scene.h"
#include <d3d12sdklayers.h>
#include <psapi.h>
#include <chrono>
#include <iostream>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("PT GBV probe D3D12 operation failed");}
static size_t Private(){PROCESS_MEMORY_COUNTERS_EX m{};m.cb=sizeof(m);GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m),sizeof(m));return m.PrivateUsage/1048576;}
int main(int argc,char** argv){try{
 const std::string mode=argc>1?argv[1]:"guarded";std::cout.setf(std::ios::unitbuf);
 if(mode!="off"){ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();if(mode!="debug"){ComPtr<ID3D12Debug1> gbv;Check(debug.As(&gbv));gbv->SetEnableGPUBasedValidation(TRUE);}}
 D3D12Device device;
 if(mode=="unguarded"||mode=="none"){ComPtr<ID3D12DebugDevice1> debugDevice;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&debugDevice)));D3D12_DEBUG_DEVICE_GPU_BASED_VALIDATION_SETTINGS settings{};settings.MaxMessagesPerCommandList=256;
  settings.DefaultShaderPatchMode=mode=="none"?D3D12_GPU_BASED_VALIDATION_SHADER_PATCH_MODE_NONE:D3D12_GPU_BASED_VALIDATION_SHADER_PATCH_MODE_UNGUARDED_VALIDATION;
  Check(debugDevice->SetDebugParameter(D3D12_DEBUG_DEVICE_PARAMETER_GPU_BASED_VALIDATION_SETTINGS,&settings,sizeof(settings)));}
 D3D12CommandContext context(device);
 auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
 Scene scene;SceneObject o;o.mesh=cube;scene.Add(o);SceneObject e=o;e.transform.position={-2,0,0};e.material.emissiveColor={4,0,0};scene.Add(e);
 D3D12RtRenderer renderer(device);renderer.Resize(64,64);renderer.SetPathOptions(true,3,false);renderer.Prepare(device,context,scene);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
 ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
 XMFLOAT3 eye{0,2,-5};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorZero(),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(1,1,.05f,100));
 auto frame=[&](const char* label){const auto start=std::chrono::steady_clock::now();context.RenderRt(target.Get(),renderer,scene,vp,eye,true);context.WaitForGpu();std::cout<<label<<": "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<<" s, private "<<Private()<<" MB"<<std::endl;};
 std::cout<<"mode "<<mode<<", start private "<<Private()<<" MB"<<std::endl;frame("first base frame");
 renderer.SetReStirPtEnabled(context,true);frame("first PT frame");frame("second PT frame");
 std::cout<<"done"<<std::endl;return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
