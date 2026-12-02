#include "Engine/renderer/D3D12/D3D12RaytracingScene.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/RtSceneLimits.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/world/Scene.h"
#include <d3dcompiler.h>
#include <d3d12sdklayers.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("RT history test D3D12 failure");}
static ComPtr<ID3D12Resource> Buffer(ID3D12Device* device,bool readback){
 D3D12_HEAP_PROPERTIES heap{};heap.Type=readback?D3D12_HEAP_TYPE_READBACK:D3D12_HEAP_TYPE_DEFAULT;
 D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=8;desc.Height=1;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 desc.Flags=readback?D3D12_RESOURCE_FLAG_NONE:D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
 ComPtr<ID3D12Resource> buffer;Check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,readback?D3D12_RESOURCE_STATE_COPY_DEST:D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&buffer)));return buffer;
}
int main(int argc,char** argv){try{
 // --quick: debug layer only (the GBV RT PSO exceeds 16 GB since the RT cinema shader, 2026-12-02).
 bool quick=false;for(int i=1;i<argc;++i)quick|=std::string(argv[i])=="--quick";
 ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
 D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;D3D12CommandContext context(device);
 ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));
 D3D12_ROOT_PARAMETER roots[3]{};for(UINT i=0;i<2;++i){roots[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;roots[i].Descriptor.ShaderRegister=i;}roots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
 D3D12_ROOT_SIGNATURE_DESC signature{3,roots};ComPtr<ID3DBlob> blob,error;Check(D3D12SerializeRootSignature(&signature,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error));ComPtr<ID3D12RootSignature> root;Check(device.GetDevice()->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)));
 wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);Check(D3DReadFileToBlob((std::filesystem::path(executable).parent_path()/L"Shaders/RtHistoryProbe.cso").c_str(),&blob));
 D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};pipeline.pRootSignature=root.Get();pipeline.CS={blob->GetBufferPointer(),blob->GetBufferSize()};ComPtr<ID3D12PipelineState> state;Check(device.GetDevice()->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&state)));
 auto output=Buffer(device.GetDevice(),false),readback=Buffer(device.GetDevice(),true);
 auto probe=[&](D3D12RaytracingScene& acceleration,Scene& scene,UINT slot,unsigned current,unsigned previous,float windTime=0,bool windEnabled=true){
  context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){
   acceleration.Update(list,scene,slot,windTime,windEnabled);list->SetComputeRootSignature(root.Get());list->SetPipelineState(state.Get());list->SetComputeRootShaderResourceView(0,acceleration.GetAddress());list->SetComputeRootShaderResourceView(1,acceleration.PreviousAddress());list->SetComputeRootUnorderedAccessView(2,output->GetGPUVirtualAddress());list->Dispatch(1,1,1);
   D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={output.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&barrier);list->CopyResource(readback.Get(),output.Get());std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(1,&barrier);
  });
  void* memory=nullptr;D3D12_RANGE range{0,8};Check(readback->Map(0,&range,&memory));auto values=static_cast<unsigned*>(memory);bool valid=values[0]==current&&values[1]==previous;D3D12_RANGE none{0,0};readback->Unmap(0,&none);if(!valid)throw std::runtime_error("Previous/current geometry snapshots do not match different frame poses");
 };
 auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
 Scene rigid;SceneObject object;object.mesh=cube;rigid.Add(object);D3D12RaytracingScene acceleration;acceleration.Build(device,context,rigid,true);
 for(unsigned i=0;i<12;++i){rigid.ObjectAt(0).transform.position.x=i%2?0:4;probe(acceleration,rigid,i%2,i%2?1:0,i%2?0:1);}
 auto asset=std::make_shared<ModelAsset>();AssetBone bone;bone.name="Root";for(unsigned i=0;i<16;++i)bone.inverseBind[i]=i%5==0?1.f:0.f;asset->bones.push_back(bone);auto pose=std::make_shared<SkeletonPose>(asset);
 auto skinVertices=std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end());for(auto& vertex:skinVertices){vertex.joints[0]=0;vertex.weights[0]=1;}
 auto skin=std::make_shared<Mesh>(device,context,skinVertices,std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));Scene animated;object.mesh=skin;object.skeleton=pose;animated.Add(object);acceleration.Build(device,context,animated,true);
 for(unsigned i=0;i<12;++i){DirectX::XMStoreFloat4x4(&pose->matrices[0],DirectX::XMMatrixTranslation(i%2?0:4,0,0));probe(acceleration,animated,i%2,i%2?1:0,i%2?0:1);}
 auto windVertices=std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end());for(auto& vertex:windVertices)vertex.position[0]*=.05f;
 auto windMesh=std::make_shared<Mesh>(device,context,windVertices,std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));Scene foliage;SceneObject leaf;leaf.mesh=windMesh;leaf.material.windStrength=.5f;leaf.material.windPhase=-.8f;foliage.Add(leaf);acceleration.Build(device,context,foliage,true);
 for(unsigned i=0;i<12;++i)probe(acceleration,foliage,i%2,i%2?1:0,i%2?0:1,i%2?0.f:1.f);
 probe(acceleration,foliage,0,1,1,1,false);probe(acceleration,foliage,1,0,1,1,true);
 // Exercise descriptor indices beyond both old capacities, not just the host-side limit.
 std::vector<std::shared_ptr<Mesh>> manyMeshes;
 for(unsigned i=0;i<96;++i)manyMeshes.push_back(std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end())));
 auto white=std::make_shared<Texture>(device,context,1,1,std::vector<std::uint8_t>{255,255,255,255});
 auto linear=std::make_shared<Texture>(device,context,1,1,std::vector<std::uint8_t>{255,255,255,255},TextureColorSpace::Linear);
 auto normal=std::make_shared<Texture>(device,context,1,1,std::vector<std::uint8_t>{128,128,255,255},TextureColorSpace::Linear);
 Scene crowded;for(unsigned i=0;i<300;++i){SceneObject instance;instance.mesh=manyMeshes[i==299?95:i%manyMeshes.size()];instance.transform.position={i==299?0.f:5.f+float(i),0,0};instance.material.emissiveColor={4,4,4};if(i==299){instance.material.albedoTexture=white;instance.material.normalTexture=normal;instance.material.roughnessTexture=linear;instance.material.metallicTexture=linear;}crowded.Add(instance);}
 D3D12RtRenderer renderer(device);renderer.Prepare(device,context,crowded);renderer.Resize(64,64);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(false,1,false);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC targetDesc{};targetDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;targetDesc.Width=targetDesc.Height=64;targetDesc.DepthOrArraySize=targetDesc.MipLevels=targetDesc.SampleDesc.Count=1;targetDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
 ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&targetDesc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
 DirectX::XMFLOAT4X4 vp;DirectX::XMStoreFloat4x4(&vp,DirectX::XMMatrixLookAtLH(DirectX::XMVectorSet(0,0,-3,1),DirectX::XMVectorZero(),DirectX::XMVectorSet(0,1,0,0))*DirectX::XMMatrixPerspectiveFovLH(1,1,.1f,300.f));
 context.RenderRt(target.Get(),renderer,crowded,vp,{0,0,-3},false);
 if(renderer.GetInstanceCount()!=300)throw std::runtime_error("Expanded RT object/mesh descriptors did not render all instances");
 Scene tooLarge;for(unsigned i=0;i<RT_MAX_OBJECTS+1;++i){SceneObject instance;instance.mesh=cube;tooLarge.Add(instance);}bool rejected=false;try{renderer.Prepare(device,context,tooLarge);}catch(const std::runtime_error&){rejected=true;}if(!rejected)throw std::runtime_error("Oversized RT scene was not rejected before descriptor writes");
 context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> data(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());Check(messages->GetMessage(i,message,&size));if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR||message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION)throw std::runtime_error(message->pDescription);}
 std::cout<<"Previous-frame rigid/skinned/wind BLAS/TLAS, alternating slots, 300 objects/96 meshes, over-capacity rejection and GPU validation passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}


