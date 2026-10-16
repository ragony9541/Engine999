#include "D3D12ClusterLod.h"
#include "D3D12Device.h"
#include "D3D12CommandContext.h"
#include "Engine/renderer/resources/Mesh.h"
#include <nvapi.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <stdexcept>
namespace e999 {
using Microsoft::WRL::ComPtr;
using namespace DirectX;
namespace {
void Check(HRESULT result,const char* message){if(FAILED(result))throw std::runtime_error(message);}
void NvCheck(NvAPI_Status result,const char* message){if(result!=NVAPI_OK){NvAPI_ShortString text{};NvAPI_GetErrorMessage(result,text);throw std::runtime_error(std::string(message)+": "+text);}}
ComPtr<ID3D12Resource> Buffer(ID3D12Device* device,UINT64 bytes,D3D12_RESOURCE_STATES state,D3D12_HEAP_TYPE type=D3D12_HEAP_TYPE_DEFAULT){D3D12_HEAP_PROPERTIES heap{};heap.Type=type;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=std::max(UINT64(256),bytes);d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;d.Flags=type==D3D12_HEAP_TYPE_DEFAULT?D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS:D3D12_RESOURCE_FLAG_NONE;ComPtr<ID3D12Resource> result;Check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,state,nullptr,IID_PPV_ARGS(&result)),"Cluster LOD allocation failed");return result;}
template<typename T>ComPtr<ID3D12Resource> Upload(ID3D12Device* device,const T* data,size_t count){auto result=Buffer(device,sizeof(T)*count,D3D12_RESOURCE_STATE_GENERIC_READ,D3D12_HEAP_TYPE_UPLOAD);void* p=nullptr;D3D12_RANGE empty{};Check(result->Map(0,&empty,&p),"Cluster LOD upload failed");std::memcpy(p,data,sizeof(T)*count);result->Unmap(0,nullptr);return result;}
NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_REQUIREMENTS_INFO Requirements(ID3D12Device5* device,const NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_INPUTS& input){NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_REQUIREMENTS_INFO info{};NVAPI_GET_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_REQUIREMENTS_INFO_PARAMS p{};p.version=NVAPI_GET_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_REQUIREMENTS_INFO_PARAMS_VER;p.pInput=&input;p.pInfo=&info;NvCheck(NvAPI_D3D12_GetRaytracingMultiIndirectClusterOperationRequirementsInfo(device,&p),"Cluster LOD requirements");return info;}
void Execute(ID3D12GraphicsCommandList4* list,const NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_DESC& description){NVAPI_RAYTRACING_EXECUTE_MULTI_INDIRECT_CLUSTER_OPERATION_PARAMS p{};p.version=NVAPI_RAYTRACING_EXECUTE_MULTI_INDIRECT_CLUSTER_OPERATION_PARAMS_VER;p.pDesc=&description;NvCheck(NvAPI_D3D12_RaytracingExecuteMultiIndirectClusterOperation(list,&p),"Cluster LOD operation");}
NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_INPUTS BlasInputs(UINT clusters){NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_INPUTS blas{};blas.maxArgCount=1;blas.flags=NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_FLAG_FAST_TRACE;blas.type=NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_TYPE_BUILD_BLAS_FROM_CLAS;blas.mode=NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_MODE_IMPLICIT_DESTINATIONS;blas.clasDesc.maxTotalClasCount=blas.clasDesc.maxClasCountPerArg=clusters;return blas;}
}
D3D12ClusterLodMesh::D3D12ClusterLodMesh(const D3D12Device& source,D3D12CommandContext& context,const Mesh& mesh){
 const auto& vertices=mesh.SourceVertices();const auto& indices=mesh.SourceIndices();if(!vertices||!indices)throw std::runtime_error("Cluster LOD needs the mesh source data.");
 ComPtr<ID3D12Device5> device;Check(source.GetDevice()->QueryInterface(IID_PPV_ARGS(&device)),"Cluster LOD Device5 missing");
 std::vector<ClusterLodVertex> input(vertices->size());XMVECTOR lo=XMVectorReplicate(1e30f),hi=XMVectorReplicate(-1e30f);
 for(size_t i=0;i<vertices->size();++i){const auto& v=(*vertices)[i];auto& c=input[i];c.position={v.position[0],v.position[1],v.position[2]};c.attributes={v.color[0],v.color[1],v.color[2],v.color[3],v.normal[0],v.normal[1],v.normal[2],v.uv[0],v.uv[1]};const auto p=XMVectorSet(v.position[0],v.position[1],v.position[2],0);lo=XMVectorMin(lo,p);hi=XMVectorMax(hi,p);}
 XMStoreFloat4(&m_Sphere,(lo+hi)*.5f);m_Sphere.w=XMVectorGetX(XMVector3Length(hi-lo))*.5f;
 m_Hierarchy=ClusterLod::Build(input,*indices);const auto& clusters=m_Hierarchy.Clusters();const UINT count=UINT(clusters.size());if(!count)throw std::runtime_error("Cluster LOD produced no clusters.");
 // Combined index buffer: cluster c at triangle c*64 (degenerate padding is never referenced).
 std::vector<std::uint32_t> combined(size_t(count)*64*3,0);UINT totalTriangles=0;
 for(UINT c=0;c<count;++c){const auto& ix=clusters[c].indices;std::copy(ix.begin(),ix.end(),combined.begin()+size_t(c)*192);totalTriangles+=UINT(ix.size()/3);}
 m_IndexCount=UINT(combined.size());if(size_t(count)*64>NVAPI_D3D12_RAYTRACING_MAXIMUM_GEOMETRY_INDEX)throw std::runtime_error("Cluster LOD primitive mapping capacity exceeded");
 m_Indices=Buffer(device.Get(),combined.size()*4,D3D12_RESOURCE_STATE_COPY_DEST);{auto staging=Upload(device.Get(),combined.data(),combined.size());context.UploadBuffer(m_Indices.Get(),staging.Get(),combined.size()*4,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);}
 // Pack per-index positions (RtClusterPack.cso), then build one CLAS per cluster.
 D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,1,0,0};D3D12_ROOT_PARAMETER roots[4]{};roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;roots[1].DescriptorTable={1,&range};roots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;roots[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;roots[3].Constants={0,0,2};
 D3D12_ROOT_SIGNATURE_DESC desc{4,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};ComPtr<ID3DBlob> blob,errors;Check(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&errors),"Cluster pack root serialization");ComPtr<ID3D12RootSignature> root;Check(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)),"Cluster pack root");
 wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);Check(D3DReadFileToBlob((std::filesystem::path(executable).parent_path()/L"Shaders/RtClusterPack.cso").c_str(),&blob),"Cluster pack shader missing");D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};pso.pRootSignature=root.Get();pso.CS={blob->GetBufferPointer(),blob->GetBufferSize()};ComPtr<ID3D12PipelineState> state;Check(device->CreateComputePipelineState(&pso,IID_PPV_ARGS(&state)),"Cluster pack PSO");
 D3D12_DESCRIPTOR_HEAP_DESC heapDesc{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};ComPtr<ID3D12DescriptorHeap> descriptors;Check(device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&descriptors)),"Cluster index descriptor heap");
 D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;view.Format=DXGI_FORMAT_R32_UINT;view.Buffer.NumElements=m_IndexCount;device->CreateShaderResourceView(m_Indices.Get(),&view,descriptors->GetCPUDescriptorHandleForHeapStart());
 m_Positions=Buffer(device.Get(),UINT64(m_IndexCount)*12,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);std::array<unsigned char,192> local;for(unsigned i=0;i<local.size();++i)local[i]=static_cast<unsigned char>(i);auto localUpload=Upload(device.Get(),local.data(),local.size());
 std::vector<NVAPI_D3D12_RAYTRACING_ACCELERATION_STRUCTURE_MULTI_INDIRECT_TRIANGLE_CLUSTER_ARGS> args(count);
 for(UINT c=0;c<count;++c){auto& a=args[c];a.clusterId=c;a.triangleCount=UINT(clusters[c].indices.size()/3);a.vertexCount=a.triangleCount*3;a.indexFormat=NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_INDEX_FORMAT_8BIT;a.baseGeometryIndexAndFlags=c*64;a.indexBufferStride=1;a.vertexBufferStride=12;a.indexBuffer=localUpload->GetGPUVirtualAddress();a.vertexBuffer=m_Positions->GetGPUVirtualAddress()+UINT64(c)*192*12;}
 auto argumentUpload=Upload(device.Get(),args.data(),args.size());
 NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_INPUTS clas{};clas.maxArgCount=count;clas.flags=NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_FLAG_FAST_TRACE;clas.type=NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_TYPE_BUILD_CLAS_FROM_TRIANGLES;clas.mode=NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_MODE_IMPLICIT_DESTINATIONS;
 clas.trianglesDesc.vertexFormat=DXGI_FORMAT_R32G32B32_FLOAT;clas.trianglesDesc.maxGeometryIndexValue=count*64;clas.trianglesDesc.maxUniqueGeometryCountPerArg=1;clas.trianglesDesc.maxTriangleCountPerArg=64;clas.trianglesDesc.maxVertexCountPerArg=192;clas.trianglesDesc.maxTotalTriangleCount=totalTriangles;clas.trianglesDesc.maxTotalVertexCount=totalTriangles*3;
 auto info=Requirements(device.Get(),clas);m_Clas=Buffer(device.Get(),info.resultDataMaxSizeInBytes,D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);auto addresses=Buffer(device.Get(),UINT64(count)*8,D3D12_RESOURCE_STATE_UNORDERED_ACCESS),scratch=Buffer(device.Get(),info.scratchDataSizeInBytes,D3D12_RESOURCE_STATE_UNORDERED_ACCESS),readback=Buffer(device.Get(),UINT64(count)*8,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_HEAP_TYPE_READBACK);
 context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){ComPtr<ID3D12GraphicsCommandList4> rayList;Check(list->QueryInterface(IID_PPV_ARGS(&rayList)),"Cluster LOD command list4 missing");ID3D12DescriptorHeap* heaps[]={descriptors.Get()};list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(root.Get());list->SetPipelineState(state.Get());
  list->SetComputeRootShaderResourceView(0,mesh.GetVertexView().BufferLocation);list->SetComputeRootDescriptorTable(1,descriptors->GetGPUDescriptorHandleForHeapStart());list->SetComputeRootUnorderedAccessView(2,m_Positions->GetGPUVirtualAddress());UINT constants[]={m_IndexCount,mesh.GetVertexView().StrideInBytes};list->SetComputeRoot32BitConstants(3,2,constants,0);list->Dispatch((m_IndexCount+63)/64,1,1);
  D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={m_Positions.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};list->ResourceBarrier(1,&barrier);
  NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_DESC operation{};operation.inputs=clas;operation.batchResultData=m_Clas->GetGPUVirtualAddress();operation.batchScratchData=scratch->GetGPUVirtualAddress();operation.destinationAddressArray={addresses->GetGPUVirtualAddress(),8};operation.indirectArgArray={argumentUpload->GetGPUVirtualAddress(),sizeof(args[0])};Execute(rayList.Get(),operation);
  barrier={};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;list->ResourceBarrier(1,&barrier);barrier={};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={addresses.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&barrier);list->CopyBufferRegion(readback.Get(),0,addresses.Get(),0,UINT64(count)*8);});
 context.WaitForGpu();void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(count)*8};Check(readback->Map(0,&read,&mapped),"Cluster LOD address readback failed");m_Addresses.resize(count);std::memcpy(m_Addresses.data(),mapped,size_t(count)*8);D3D12_RANGE none{0,0};readback->Unmap(0,&none);
 for(auto address:m_Addresses)if(!address)throw std::runtime_error("Cluster LOD CLAS build returned a null address.");
}
void D3D12ClusterLodInstance::SelectFinest(){m_Selected.clear();m_Triangles=0;const auto& clusters=m_Mesh->Hierarchy().Clusters();for(UINT c=0;c<UINT(clusters.size());++c)if(clusters[c].refined<0){m_Selected.push_back(c);m_Triangles+=UINT(clusters[c].indices.size()/3);}m_LastCamera={1e30f,1e30f,1e30f};}
bool D3D12ClusterLodInstance::Select(const DirectX::XMFLOAT3& camera,float projectionScale,float errorPixels){
 using namespace DirectX;const auto sphere=m_Mesh->Sphere();const float distance=std::max(XMVectorGetX(XMVector3Length(XMLoadFloat3(&camera)-XMVectorSet(sphere.x,sphere.y,sphere.z,0)))-sphere.w,sphere.w*.05f);
 // Hysteresis: re-cut only after the camera moved 2% of its distance to the mesh (or settings changed).
 if(projectionScale==m_LastScale&&errorPixels==m_LastError&&XMVectorGetX(XMVector3Length(XMLoadFloat3(&camera)-XMLoadFloat3(&m_LastCamera)))<.02f*distance)return false;
 m_LastCamera=camera;m_LastScale=projectionScale;m_LastError=errorPixels;
 auto selected=m_Mesh->Hierarchy().Select({camera.x,camera.y,camera.z},projectionScale,errorPixels,.01f);if(selected.empty())return false;std::sort(selected.begin(),selected.end());if(selected==m_Selected)return false;
 m_Selected=std::move(selected);m_Triangles=0;for(auto c:m_Selected)m_Triangles+=UINT(m_Mesh->Hierarchy().Clusters()[c].indices.size()/3);return true;
}
D3D12_GPU_VIRTUAL_ADDRESS D3D12ClusterLodInstance::Build(ID3D12Device5* device,ID3D12GraphicsCommandList4* list,UINT slot){
 if(m_Selected.empty())SelectFinest();const UINT count=UINT(m_Selected.size());const unsigned target=m_Next;m_Next^=1u;
 auto info=Requirements(device,BlasInputs(count));
 if(m_BlasBytes[target]<info.resultDataMaxSizeInBytes){m_BlasBytes[target]=info.resultDataMaxSizeInBytes+info.resultDataMaxSizeInBytes/4;m_Blas[target]=Buffer(device,m_BlasBytes[target],D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);}
 if(m_ScratchBytes<info.scratchDataSizeInBytes){m_ScratchBytes=info.scratchDataSizeInBytes+info.scratchDataSizeInBytes/4;m_Scratch=Buffer(device,m_ScratchBytes,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);}
 if(!m_Destination)m_Destination=Buffer(device,8,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
 const UINT64 bytes=64+UINT64(count)*8;auto& upload=m_Upload[slot&1];if(m_UploadBytes[slot&1]<bytes){m_UploadBytes[slot&1]=bytes+bytes/2;upload=Buffer(device,m_UploadBytes[slot&1],D3D12_RESOURCE_STATE_GENERIC_READ,D3D12_HEAP_TYPE_UPLOAD);}
 void* mapped=nullptr;D3D12_RANGE none{0,0};Check(upload->Map(0,&none,&mapped),"Cluster LOD upload map failed");auto* vas=reinterpret_cast<D3D12_GPU_VIRTUAL_ADDRESS*>(static_cast<unsigned char*>(mapped)+64);for(UINT i=0;i<count;++i)vas[i]=m_Mesh->Clas(m_Selected[i]);
 NVAPI_D3D12_RAYTRACING_ACCELERATION_STRUCTURE_MULTI_INDIRECT_CLUSTER_ARGS args{};args.clusterCount=count;args.clusterVAs=upload->GetGPUVirtualAddress()+64;std::memcpy(mapped,&args,sizeof(args));upload->Unmap(0,nullptr);
 NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_DESC operation{};operation.inputs=BlasInputs(count);operation.batchResultData=m_Blas[target]->GetGPUVirtualAddress();operation.batchScratchData=m_Scratch->GetGPUVirtualAddress();operation.destinationAddressArray={m_Destination->GetGPUVirtualAddress(),8};operation.indirectArgArray={upload->GetGPUVirtualAddress(),sizeof(args)};Execute(list,operation);
 D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;list->ResourceBarrier(1,&barrier);m_Address=m_Blas[target]->GetGPUVirtualAddress();return m_Address;
}
}
