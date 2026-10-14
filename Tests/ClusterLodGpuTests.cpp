#include "Engine/assets/ClusterLod.h"
#include "Engine/renderer/D3D12/D3D12RaytracingScene.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/world/Scene.h"
#include <d3d12sdklayers.h>
#include <d3dcompiler.h>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT value){if(FAILED(value))throw std::runtime_error("Cluster LOD GPU operation failed.");}
static void Need(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int wmain(int argc,wchar_t** argv){try{
    Need(argc==2,"Pass cluster ray test shader.");ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(true);
    D3D12Device device;D3D12CommandContext context(device);auto* gpu=device.GetDevice();Need(D3D12MegaGeometry::Supported(gpu),"Native CLAS unsupported.");ComPtr<ID3D12InfoQueue> messages;Check(gpu->QueryInterface(IID_PPV_ARGS(&messages)));
    std::vector<ClusterLodVertex> source;std::vector<MeshVertex> vertices;std::vector<std::uint32_t> original;
    for(unsigned y=0;y<=64;++y)for(unsigned x=0;x<=64;++x){ClusterLodVertex v;v.position={float(x),.4f*std::sin(x*.2f)*std::cos(y*.2f),float(y)};v.attributes={1,1,1,1,0,1,0,float(x)/64,float(y)/64};source.push_back(v);MeshVertex m{};std::memcpy(m.position,v.position.data(),12);std::memcpy(m.color,v.attributes.data(),36);vertices.push_back(m);}
    for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x){unsigned a=y*65+x,b=a+1,c=a+65,d=c+1;original.insert(original.end(),{a,c,b,b,c,d});}
    const auto hierarchy=ClusterLod::Build(source,original);
    auto buffer=[&](D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES state,D3D12_RESOURCE_FLAGS flags){D3D12_HEAP_PROPERTIES hp{};hp.Type=type;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=256*16;d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;d.Flags=flags;ComPtr<ID3D12Resource> r;Check(gpu->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,state,nullptr,IID_PPV_ARGS(&r)));return r;};
    auto output=buffer(D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS),readback=buffer(D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_FLAG_NONE);
    D3D12_ROOT_PARAMETER parameters[2]{};parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;D3D12_ROOT_SIGNATURE_DESC rootDesc{};rootDesc.NumParameters=2;rootDesc.pParameters=parameters;ComPtr<ID3DBlob> bytes,error,shader;Check(D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&bytes,&error));ComPtr<ID3D12RootSignature> root;Check(gpu->CreateRootSignature(0,bytes->GetBufferPointer(),bytes->GetBufferSize(),IID_PPV_ARGS(&root)));Check(D3DReadFileToBlob(argv[1],&shader));D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};pso.pRootSignature=root.Get();pso.CS={shader->GetBufferPointer(),shader->GetBufferSize()};ComPtr<ID3D12PipelineState> pipeline;Check(gpu->CreateComputePipelineState(&pso,IID_PPV_ARGS(&pipeline)));
    auto trace=[&](float distance){auto selected=hierarchy.Select({32,distance,32},1024,distance<10?.000001f:2.f,.01f);std::vector<std::uint32_t> indices;for(auto id:selected){const auto& ix=hierarchy.Clusters().at(id).indices;indices.insert(indices.end(),ix.begin(),ix.end());}
        Scene scene;SceneObject object;object.mesh=std::make_shared<Mesh>(device,context,vertices,indices);scene.Add(object);D3D12RaytracingScene acceleration;Need(acceleration.Build(device,context,scene,false,true),"CLAS LOD scene did not build.");Need(acceleration.MegaGeometryClusters()>0,"No native clusters built.");
        context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){list->SetComputeRootSignature(root.Get());list->SetPipelineState(pipeline.Get());list->SetComputeRootShaderResourceView(0,acceleration.GetAddress());list->SetComputeRootUnorderedAccessView(1,output->GetGPUVirtualAddress());list->Dispatch(2,2,1);D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={output.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);list->CopyBufferRegion(readback.Get(),0,output.Get(),0,256*16);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
        void* mapped=nullptr;D3D12_RANGE range{0,256*16};Check(readback->Map(0,&range,&mapped));std::vector<DirectX::XMFLOAT4> hits(256);std::memcpy(hits.data(),mapped,256*16);D3D12_RANGE none{};readback->Unmap(0,&none);
        for(const auto& hit:hits){Need(std::isfinite(hit.x)&&hit.x>4.5f&&hit.x<5.5f,"LOD lost ray coverage.");unsigned triangle=unsigned(hit.y);Need(triangle<indices.size()/3,"CLAS primitive mapping escaped its selected geometry.");const auto& a=vertices[indices[triangle*3]],&b=vertices[indices[triangle*3+1]],&c=vertices[indices[triangle*3+2]];float y=a.position[1]*(1-hit.z-hit.w)+b.position[1]*hit.z+c.position[1]*hit.w;Need(std::abs((5-hit.x)-y)<.0001f,"CLAS attributes no longer match the selected primitive.");}
        std::cout<<"LOD distance="<<distance<<" triangles="<<indices.size()/3<<" native clusters="<<acceleration.MegaGeometryClusters()<<" hits="<<hits.size()<<'\n';return hits;};
    const auto nearHits=trace(2),farHits=trace(1000000),restored=trace(2);double maximumError=0;for(std::size_t i=0;i<nearHits.size();++i){maximumError=std::max(maximumError,double(std::abs(nearHits[i].x-farHits[i].x)));Need(std::abs(nearHits[i].x-restored[i].x)<.00001f,"Near LOD did not restore.");}Need(maximumError<.8,"Far LOD terrain error exceeds fixture amplitude.");
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"Native CLAS/BLAS hierarchy cuts, attribute mapping, nearHits/farHits/nearHits and GPU validation passed; runtime selection/streaming remains pending. Max distance error="<<maximumError<<'\n';return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
