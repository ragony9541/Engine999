#include "D3D12Omm.h"
#include "D3D12Lss.h"
#include "D3D12CommandContext.h"
#include "Engine/core/Log.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Material.h"
#include "Engine/renderer/resources/Texture.h"
#include <omm.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>
#include <filesystem>
#include <unordered_map>
#include <array>
namespace e999 {
namespace {
using Microsoft::WRL::ComPtr;
std::mutex pipelineCreation;
void NvCheck(NvAPI_Status status,const char* action){if(status!=NVAPI_OK){NvAPI_ShortString message{};NvAPI_GetErrorMessage(status,message);throw std::runtime_error(std::string(action)+": "+message);}}
void Check(ommResult status,const char* action){if(status!=ommResult_SUCCESS)throw std::runtime_error(std::string(action)+": "+std::to_string(int(status)));}
void Message(ommMessageSeverity,const char* message,void*){Log::Info((std::string("OMM: ")+message).c_str());}
struct Baker {
    ommBaker baker=nullptr;ommCpuTexture texture=nullptr;ommCpuBakeResult result=nullptr,upperResult=nullptr;
    ~Baker(){if(upperResult)ommCpuDestroyBakeResult(upperResult);if(result)ommCpuDestroyBakeResult(result);if(texture)ommCpuDestroyTexture(baker,texture);if(baker)ommDestroyBaker(baker);}
};
ComPtr<ID3D12Resource> Buffer(ID3D12Device* device,UINT64 bytes,bool upload){
    D3D12_HEAP_PROPERTIES heap{};heap.Type=upload?D3D12_HEAP_TYPE_UPLOAD:D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=std::max(UINT64(256),bytes);desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Flags=upload?D3D12_RESOURCE_FLAG_NONE:D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ComPtr<ID3D12Resource> result;if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,upload?D3D12_RESOURCE_STATE_GENERIC_READ:D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&result))))throw std::runtime_error("OMM allocation failed");return result;
}
ComPtr<ID3D12Resource> Upload(ID3D12Device* device,const void* data,size_t size){auto result=Buffer(device,size,true);void* mapped=nullptr;D3D12_RANGE empty{};if(FAILED(result->Map(0,&empty,&mapped)))throw std::runtime_error("OMM upload map failed");if(size)std::memcpy(mapped,data,size);result->Unmap(0,nullptr);return result;}
NVAPI_D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT Format(uint16_t format){if(format==ommFormat_OC1_4_State)return NVAPI_D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT_OC1_4_STATE;if(format==ommFormat_OC1_2_State)return NVAPI_D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT_OC1_2_STATE;throw std::runtime_error("Invalid OMM format");}
struct ConservativeBake {
    std::vector<unsigned char> data;
    std::vector<ommCpuOpacityMicromapDesc> descriptors;
    std::vector<uint32_t> indices;
    std::vector<ommCpuOpacityMicromapUsageCount> descHistogram,indexHistogram;
    ommCpuBakeResultDesc Desc()const{ommCpuBakeResultDesc result{};result.arrayData=data.data();result.arrayDataSize=UINT(data.size());result.descArray=descriptors.data();result.descArrayCount=UINT(descriptors.size());result.descArrayHistogram=descHistogram.data();result.descArrayHistogramCount=UINT(descHistogram.size());result.indexBuffer=indices.data();result.indexCount=UINT(indices.size());result.indexFormat=ommIndexFormat_UINT_32;result.indexHistogram=indexHistogram.data();result.indexHistogramCount=UINT(indexHistogram.size());return result;}
};
int32_t TriangleIndex(const ommCpuBakeResultDesc& bake,UINT triangle){int32_t index;std::memcpy(&index,static_cast<const unsigned char*>(bake.indexBuffer)+triangle*sizeof(index),sizeof(index));return index;}
unsigned State(const ommCpuBakeResultDesc& bake,int32_t index,UINT micro){if(index<0){switch(index){case -1:return 0;case -2:return 1;case -3:return 2;case -4:return 3;default:throw std::runtime_error("Invalid OMM special index");}}const auto& descriptor=bake.descArray[index];if(descriptor.format!=ommFormat_OC1_4_State)throw std::runtime_error("Expected four-state OMM");return (static_cast<const unsigned char*>(bake.arrayData)[descriptor.offset+micro/4]>>((micro%4)*2))&3;}
ConservativeBake Merge(const ommCpuBakeResultDesc& lower,const ommCpuBakeResultDesc& upper){
    ConservativeBake merged;merged.indices.resize(lower.indexCount);std::unordered_map<std::string,UINT> duplicate;std::array<UINT,9> descriptorCounts{},indexCounts{};
    for(UINT triangle=0;triangle<lower.indexCount;++triangle){int32_t a=TriangleIndex(lower,triangle),b=TriangleIndex(upper,triangle);UINT level=a>=0?lower.descArray[a].subdivisionLevel:b>=0?upper.descArray[b].subdivisionLevel:0;
        if(a>=0&&b>=0&&lower.descArray[a].subdivisionLevel!=upper.descArray[b].subdivisionLevel){merged.indices[triangle]=UINT(-4);continue;}
        const UINT microCount=1u<<(2*level);std::vector<unsigned char> payload(std::max(1u,microCount/4));unsigned first=4;bool uniform=true;for(UINT micro=0;micro<microCount;++micro){unsigned low=State(lower,a,micro),high=State(upper,b,micro);unsigned state=(low==high&&low<2)?low:3;if(first==4)first=state;else uniform&=first==state;payload[micro/4]|=static_cast<unsigned char>(state<<((micro%4)*2));}
        if(uniform){merged.indices[triangle]=UINT(first==0?-1:first==1?-2:-4);continue;}
        std::string key(1,static_cast<char>(level));key.append(reinterpret_cast<const char*>(payload.data()),payload.size());auto found=duplicate.find(key);UINT index;
        if(found!=duplicate.end())index=found->second;else{size_t offset=(merged.data.size()+3)&~size_t(3);if(offset+payload.size()>64u*1024*1024){merged.indices[triangle]=UINT(-4);continue;}merged.data.resize(offset);index=UINT(merged.descriptors.size());merged.descriptors.push_back({UINT(offset),static_cast<uint16_t>(level),static_cast<uint16_t>(ommFormat_OC1_4_State)});merged.data.insert(merged.data.end(),payload.begin(),payload.end());duplicate.emplace(std::move(key),index);++descriptorCounts[level];}
        merged.indices[triangle]=index;++indexCounts[level];
    }
    for(UINT level=0;level<9;++level){if(descriptorCounts[level])merged.descHistogram.push_back({descriptorCounts[level],static_cast<uint16_t>(level),static_cast<uint16_t>(ommFormat_OC1_4_State)});if(indexCounts[level])merged.indexHistogram.push_back({indexCounts[level],static_cast<uint16_t>(level),static_cast<uint16_t>(ommFormat_OC1_4_State)});}return merged;
}
}
bool D3D12Omm::Supported(ID3D12Device* device){if(NvAPI_Initialize()!=NVAPI_OK)return false;NVAPI_D3D12_RAYTRACING_OPACITY_MICROMAP_CAPS caps{};return NvAPI_D3D12_GetRaytracingCaps(device,NVAPI_D3D12_RAYTRACING_CAPS_TYPE_OPACITY_MICROMAP,&caps,sizeof(caps))==NVAPI_OK&&(caps&NVAPI_D3D12_RAYTRACING_OPACITY_MICROMAP_CAP_STANDARD);}
OmmPipelineScope::OmmPipelineScope(ID3D12Device* device,bool enabled,bool lss):m_Lock(pipelineCreation){if(!enabled&&!lss)return;if(enabled&&!D3D12Omm::Supported(device))throw std::runtime_error("Native OMM pipeline support unavailable");if(lss&&!D3D12Lss::Supported(device))throw std::runtime_error("Native LSS pipeline support unavailable");if(FAILED(device->QueryInterface(IID_PPV_ARGS(&m_Device))))throw std::runtime_error("Native pipeline requires Device5");NVAPI_D3D12_SET_CREATE_PIPELINE_STATE_OPTIONS_PARAMS params{};params.version=NVAPI_D3D12_SET_CREATE_PIPELINE_STATE_OPTIONS_PARAMS_VER;params.flags=static_cast<NVAPI_D3D12_PIPELINE_CREATION_STATE_FLAGS>((enabled?NVAPI_D3D12_PIPELINE_CREATION_STATE_FLAGS_ENABLE_OMM_SUPPORT:0)|(lss?NVAPI_D3D12_PIPELINE_CREATION_STATE_FLAGS_ENABLE_LSS_SUPPORT:0));NvCheck(NvAPI_D3D12_SetCreatePipelineStateOptions(m_Device.Get(),&params),"Enable native pipeline creation");}
OmmPipelineScope::~OmmPipelineScope(){if(m_Device){NVAPI_D3D12_SET_CREATE_PIPELINE_STATE_OPTIONS_PARAMS params{};params.version=NVAPI_D3D12_SET_CREATE_PIPELINE_STATE_OPTIONS_PARAMS_VER;NvAPI_D3D12_SetCreatePipelineStateOptions(m_Device.Get(),&params);}}
std::shared_ptr<D3D12Omm> D3D12Omm::BakeMesh(const D3D12Device& device,D3D12CommandContext& context,const Mesh& mesh,const Material& material,UINT level){
    context.WaitForGpu();const auto vertex=mesh.GetVertexView();const auto index=mesh.GetIndexView();
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=UINT64(vertex.SizeInBytes)+index.SizeInBytes;desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;if(FAILED(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback))))throw std::runtime_error("OMM mesh readback allocation failed");
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER barriers[2]{};for(auto& barrier:barriers){barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;}barriers[0].Transition.pResource=mesh.GetVertexResource();barriers[0].Transition.StateBefore=D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;barriers[1].Transition.pResource=mesh.GetIndexResource();barriers[1].Transition.StateBefore=D3D12_RESOURCE_STATE_INDEX_BUFFER|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;list->ResourceBarrier(2,barriers);list->CopyBufferRegion(readback.Get(),0,mesh.GetVertexResource(),0,vertex.SizeInBytes);list->CopyBufferRegion(readback.Get(),vertex.SizeInBytes,mesh.GetIndexResource(),0,index.SizeInBytes);for(auto& barrier:barriers)std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(2,barriers);});
    void* mapped=nullptr;D3D12_RANGE range{0,SIZE_T(desc.Width)};if(FAILED(readback->Map(0,&range,&mapped)))throw std::runtime_error("OMM mesh readback map failed");
    std::vector<float> uv(size_t(vertex.SizeInBytes/vertex.StrideInBytes)*2);for(size_t i=0;i<uv.size()/2;++i){float sourceUv[2];std::memcpy(sourceUv,static_cast<const unsigned char*>(mapped)+i*vertex.StrideInBytes+offsetof(MeshVertex,uv),sizeof(sourceUv));uv[i*2]=sourceUv[0]*material.uvScale.x;uv[i*2+1]=sourceUv[1]*material.uvScale.y;}
    std::vector<UINT> indices(mesh.GetIndexCount());const auto* indexData=static_cast<const unsigned char*>(mapped)+vertex.SizeInBytes;for(size_t i=0;i<indices.size();++i){if(index.Format==DXGI_FORMAT_R32_UINT)std::memcpy(&indices[i],indexData+i*4,4);else{uint16_t value;std::memcpy(&value,indexData+i*2,2);indices[i]=value;}}
    D3D12_RANGE none{};readback->Unmap(0,&none);UINT width=1,height=1;std::vector<float> alpha{material.baseColor.w};if(material.albedoTexture){const auto texture=material.albedoTexture->GetResource()->GetDesc();width=UINT(texture.Width);height=texture.Height;alpha=material.albedoTexture->ReadBaseAlpha(device,context,material.baseColor.w);}return Bake(device,context,alpha,width,height,uv,indices,material.alphaCutoff,level);
}
std::shared_ptr<D3D12Omm> D3D12Omm::Bake(const D3D12Device& source,D3D12CommandContext& context,const std::vector<float>& alpha,UINT width,UINT height,const std::vector<float>& uv,const std::vector<UINT>& indices,float cutoff,UINT level){
    if(!Supported(source.GetDevice()))throw std::runtime_error("Native OMM unsupported by this GPU/driver");
    if(!width||!height||alpha.size()!=size_t(width)*height||uv.size()%2||indices.empty()||indices.size()%3||level>8||!std::isfinite(cutoff))throw std::invalid_argument("Invalid OMM bake input");
    for(auto index:indices)if(index>=uv.size()/2)throw std::invalid_argument("OMM UV index out of range");
    static HMODULE runtime=[](){wchar_t executable[32768]{};if(!GetModuleFileNameW(nullptr,executable,32768))throw std::runtime_error("OMM executable path unavailable");auto path=std::filesystem::path(executable).parent_path()/L"omm-lib.dll";auto module=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);if(!module)throw std::runtime_error("OMM runtime missing from executable directory");return module;}();(void)runtime;
    auto fallback=[&](){auto backend=std::make_shared<D3D12Omm>();std::vector<UINT> unknown(indices.size()/3,UINT(-4));backend->m_Indices=Upload(source.GetDevice(),unknown.data(),unknown.size()*sizeof(UINT));Log::Info("OMM bake workload budget exceeded: retaining exact shader alpha tests.");return backend;}; Baker bake;auto creation=ommBakerCreationDescDefault();creation.type=ommBakerType_CPU;creation.messageInterface.messageCallback=Message;Check(ommCreateBaker(&creation,&bake.baker),"OMM baker creation");
    ommCpuTextureMipDesc mip{width,height,0,alpha.data()};auto texture=ommCpuTextureDescDefault();texture.format=ommCpuTextureFormat_FP32;texture.mips=&mip;texture.mipCount=1;Check(ommCpuCreateTexture(bake.baker,&texture,&bake.texture),"OMM alpha texture");
    auto input=ommCpuBakeInputDescDefault();input.texture=bake.texture;input.alphaMode=ommAlphaMode_Test;input.texCoordFormat=ommTexCoordFormat_UV32_FLOAT;input.texCoords=uv.data();input.texCoordStrideInBytes=sizeof(float)*2;input.indexFormat=ommIndexFormat_UINT_32;input.indexBuffer=indices.data();input.indexCount=UINT(indices.size());input.runtimeSamplerDesc.addressingMode=ommTextureAddressMode_Wrap;input.runtimeSamplerDesc.filter=ommTextureFilterMode_Linear;
    // Widen uncertain alpha boundaries conservatively for hardware filtering precision.
    input.alphaCutoff=std::nextafter(cutoff,-INFINITY);input.maxSubdivisionLevel=static_cast<uint8_t>(level);input.dynamicSubdivisionScale=0;input.nearDuplicateDeduplicationFactor=0;input.maxArrayDataSize=64u*1024*1024;input.maxWorkloadSize=1ull<<28;input.bakeFlags=ommCpuBakeFlags(ommCpuBakeFlags_Force32BitIndices|ommCpuBakeFlags_EnableValidation);
    float maximumAlpha=0;for(float value:alpha)maximumAlpha=std::max(maximumAlpha,std::abs(value));float tolerance=maximumAlpha/128.f+1e-6f;input.alphaCutoff=cutoff-tolerance;
    auto lowerStatus=ommCpuBake(bake.baker,&input,&bake.result);if(lowerStatus==ommResult_WORKLOAD_TOO_BIG)return fallback();Check(lowerStatus,"OMM lower-bound CPU bake");const ommCpuBakeResultDesc* lower=nullptr;Check(ommCpuGetBakeResultDesc(bake.result,&lower),"OMM lower result");input.alphaCutoff=cutoff+tolerance;auto upperStatus=ommCpuBake(bake.baker,&input,&bake.upperResult);if(upperStatus==ommResult_WORKLOAD_TOO_BIG)return fallback();Check(upperStatus,"OMM upper-bound CPU bake");const ommCpuBakeResultDesc* upper=nullptr;Check(ommCpuGetBakeResultDesc(bake.upperResult,&upper),"OMM upper result");
    auto conservative=Merge(*lower,*upper);auto merged=conservative.Desc();const auto* result=&merged;
    auto backend=std::make_shared<D3D12Omm>();auto device=source.GetDevice();backend->m_Indices=Upload(device,result->indexBuffer,size_t(result->indexCount)*sizeof(UINT));backend->m_Micromaps=result->descArrayCount;
    for(UINT i=0;i<result->indexHistogramCount;++i){const auto& h=result->indexHistogram[i];backend->m_Usage.push_back({h.count,h.subdivisionLevel,Format(h.format)});}
    if(!result->descArrayCount)return backend;
    std::vector<NVAPI_D3D12_RAYTRACING_OPACITY_MICROMAP_DESC> descriptors;for(UINT i=0;i<result->descArrayCount;++i){const auto& d=result->descArray[i];descriptors.push_back({d.offset,d.subdivisionLevel,static_cast<NvU16>(Format(d.format))});}
    std::vector<NVAPI_D3D12_RAYTRACING_OPACITY_MICROMAP_USAGE_COUNT> usage;for(UINT i=0;i<result->descArrayHistogramCount;++i){const auto& h=result->descArrayHistogram[i];usage.push_back({h.count,h.subdivisionLevel,Format(h.format)});}
    auto data=Upload(device,result->arrayData,result->arrayDataSize),desc=Upload(device,descriptors.data(),descriptors.size()*sizeof(descriptors[0]));
    NVAPI_D3D12_BUILD_RAYTRACING_OPACITY_MICROMAP_ARRAY_INPUTS inputs{};inputs.flags=NVAPI_D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BUILD_FLAG_PREFER_FAST_TRACE;inputs.numOMMUsageCounts=UINT(usage.size());inputs.pOMMUsageCounts=usage.data();inputs.inputBuffer=data->GetGPUVirtualAddress();inputs.perOMMDescs={desc->GetGPUVirtualAddress(),sizeof(descriptors[0])};
    ComPtr<ID3D12Device5> rayDevice;if(FAILED(device->QueryInterface(IID_PPV_ARGS(&rayDevice))))throw std::runtime_error("OMM requires Device5");NVAPI_D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_PREBUILD_INFO info{};NVAPI_GET_RAYTRACING_OPACITY_MICROMAP_ARRAY_PREBUILD_INFO_PARAMS prebuild{};prebuild.version=NVAPI_GET_RAYTRACING_OPACITY_MICROMAP_ARRAY_PREBUILD_INFO_PARAMS_VER;prebuild.pDesc=&inputs;prebuild.pInfo=&info;NvCheck(NvAPI_D3D12_GetRaytracingOpacityMicromapArrayPrebuildInfo(rayDevice.Get(),&prebuild),"OMM prebuild");
    backend->m_Array=Buffer(device,info.resultDataMaxSizeInBytes,false);auto scratch=Buffer(device,info.scratchDataSizeInBytes,false);
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){ComPtr<ID3D12GraphicsCommandList4> rayList;if(FAILED(list->QueryInterface(IID_PPV_ARGS(&rayList))))throw std::runtime_error("OMM requires command list4");NVAPI_D3D12_BUILD_RAYTRACING_OPACITY_MICROMAP_ARRAY_DESC build{};build.inputs=inputs;build.destOpacityMicromapArrayData=backend->m_Array->GetGPUVirtualAddress();build.scratchOpacityMicromapArrayData=scratch->GetGPUVirtualAddress();NVAPI_BUILD_RAYTRACING_OPACITY_MICROMAP_ARRAY_PARAMS params{};params.version=NVAPI_BUILD_RAYTRACING_OPACITY_MICROMAP_ARRAY_PARAMS_VER;params.pDesc=&build;NvCheck(NvAPI_D3D12_BuildRaytracingOpacityMicromapArray(rayList.Get(),&params),"Native OMM array build");D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;barrier.UAV.pResource=backend->m_Array.Get();list->ResourceBarrier(1,&barrier);});return backend;
}
NVAPI_D3D12_RAYTRACING_GEOMETRY_OMM_ATTACHMENT_DESC D3D12Omm::Attachment()const{NVAPI_D3D12_RAYTRACING_GEOMETRY_OMM_ATTACHMENT_DESC result{};result.opacityMicromapIndexBuffer={m_Indices->GetGPUVirtualAddress(),sizeof(UINT)};result.opacityMicromapIndexFormat=DXGI_FORMAT_R32_UINT;result.opacityMicromapArray=m_Array?m_Array->GetGPUVirtualAddress():0;result.numOMMUsageCounts=UINT(m_Usage.size());result.pOMMUsageCounts=m_Usage.data();return result;}
namespace {
NVAPI_D3D12_RAYTRACING_GEOMETRY_DESC_EX Geometry(const D3D12Omm& omm,const D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC& triangles){NVAPI_D3D12_RAYTRACING_GEOMETRY_DESC_EX result{};result.type=NVAPI_D3D12_RAYTRACING_GEOMETRY_TYPE_OMM_TRIANGLES_EX;result.ommTriangles.triangles=triangles;result.ommTriangles.ommAttachment=omm.Attachment();return result;}
NVAPI_D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS_EX Inputs(const NVAPI_D3D12_RAYTRACING_GEOMETRY_DESC_EX& geometry,bool dynamic,bool update){NVAPI_D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS_EX result{};result.type=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;result.flags=static_cast<NVAPI_D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS_EX>(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE|(dynamic?D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE:0)|(update?D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE:0));result.numDescs=1;result.descsLayout=D3D12_ELEMENTS_LAYOUT_ARRAY;result.geometryDescStrideInBytes=sizeof(geometry);result.pGeometryDescs=&geometry;return result;}
}
D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO D3D12Omm::Prebuild(ID3D12Device5* device,const D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC& triangles,bool dynamic)const{auto geometry=Geometry(*this,triangles);auto inputs=Inputs(geometry,dynamic,false);D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO result{};NVAPI_GET_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO_EX_PARAMS params{};params.version=NVAPI_GET_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO_EX_PARAMS_VER;params.pDesc=&inputs;params.pInfo=&result;NvCheck(NvAPI_D3D12_GetRaytracingAccelerationStructurePrebuildInfoEx(device,&params),"OMM BLAS prebuild");return result;}
void D3D12Omm::RecordBlas(ID3D12GraphicsCommandList4* list,const D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC& triangles,D3D12_GPU_VIRTUAL_ADDRESS destination,D3D12_GPU_VIRTUAL_ADDRESS scratch,bool dynamic,bool update)const{auto geometry=Geometry(*this,triangles);NVAPI_D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC_EX build{};build.inputs=Inputs(geometry,dynamic,update);build.destAccelerationStructureData=destination;build.sourceAccelerationStructureData=update?destination:0;build.scratchAccelerationStructureData=scratch;NVAPI_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_EX_PARAMS params{};params.version=NVAPI_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_EX_PARAMS_VER;params.pDesc=&build;NvCheck(NvAPI_D3D12_BuildRaytracingAccelerationStructureEx(list,&params),"OMM BLAS build");}
}







