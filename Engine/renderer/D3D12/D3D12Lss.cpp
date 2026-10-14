#include "D3D12Lss.h"
#include <nvapi.h>
#include <stdexcept>
namespace e999 {
namespace {
void Check(NvAPI_Status status,const char* operation){if(status!=NVAPI_OK)throw std::runtime_error(operation);}
NVAPI_D3D12_RAYTRACING_GEOMETRY_DESC_EX Geometry(const D3D12_VERTEX_BUFFER_VIEW& vertices){
    if(!vertices.BufferLocation||vertices.StrideInBytes<48||!vertices.SizeInBytes||vertices.SizeInBytes%vertices.StrideInBytes||((vertices.SizeInBytes/vertices.StrideInBytes)%2))throw std::invalid_argument("LSS requires endpoint pairs with radius at byte 44.");
    const auto count=vertices.SizeInBytes/vertices.StrideInBytes;
    if(count>200000)throw std::invalid_argument("LSS supports at most 100000 segments per mesh.");
    NVAPI_D3D12_RAYTRACING_GEOMETRY_DESC_EX geometry{};geometry.type=NVAPI_D3D12_RAYTRACING_GEOMETRY_TYPE_LSS_EX;geometry.flags=D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
    geometry.lss.vertexCount=count;geometry.lss.primitiveCount=count/2;
    geometry.lss.vertexPositionBuffer={vertices.BufferLocation,vertices.StrideInBytes};geometry.lss.vertexPositionFormat=DXGI_FORMAT_R32G32B32_FLOAT;
    geometry.lss.vertexRadiusBuffer={vertices.BufferLocation+44,vertices.StrideInBytes};geometry.lss.vertexRadiusFormat=DXGI_FORMAT_R32_FLOAT;
    geometry.lss.primitiveFormat=NVAPI_D3D12_RAYTRACING_LSS_PRIMITIVE_FORMAT_LIST;geometry.lss.endcapMode=NVAPI_D3D12_RAYTRACING_LSS_ENDCAP_MODE_CHAINED;return geometry;
}
NVAPI_D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS_EX Inputs(const NVAPI_D3D12_RAYTRACING_GEOMETRY_DESC_EX& geometry,bool dynamic,bool update){
    NVAPI_D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS_EX input{};
    input.type=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;input.numDescs=1;input.descsLayout=D3D12_ELEMENTS_LAYOUT_ARRAY;input.pGeometryDescs=&geometry;input.geometryDescStrideInBytes=sizeof(geometry);
    input.flags=static_cast<NVAPI_D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS_EX>(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE|(dynamic?D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE:0)|(update?D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE:0));return input;
}
}
bool D3D12Lss::Supported(ID3D12Device* device){
    if(NvAPI_Initialize()!=NVAPI_OK)return false;NVAPI_D3D12_RAYTRACING_LINEAR_SWEPT_SPHERES_CAPS caps{};
    return NvAPI_D3D12_GetRaytracingCaps(device,NVAPI_D3D12_RAYTRACING_CAPS_TYPE_LINEAR_SWEPT_SPHERES,&caps,sizeof(caps))==NVAPI_OK&&(caps&NVAPI_D3D12_RAYTRACING_LINEAR_SWEPT_SPHERES_CAP_STANDARD);
}
D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO D3D12Lss::Prebuild(ID3D12Device5* device,const D3D12_VERTEX_BUFFER_VIEW& vertices,bool dynamic){
    auto geometry=Geometry(vertices);auto input=Inputs(geometry,dynamic,false);D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};NVAPI_GET_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO_EX_PARAMS params{};
    params.version=NVAPI_GET_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO_EX_PARAMS_VER;params.pDesc=&input;params.pInfo=&info;Check(NvAPI_D3D12_GetRaytracingAccelerationStructurePrebuildInfoEx(device,&params),"LSS BLAS prebuild failed.");return info;
}
void D3D12Lss::RecordBlas(ID3D12GraphicsCommandList4* list,const D3D12_VERTEX_BUFFER_VIEW& vertices,D3D12_GPU_VIRTUAL_ADDRESS destination,D3D12_GPU_VIRTUAL_ADDRESS scratch,bool dynamic,bool update){
    auto geometry=Geometry(vertices);NVAPI_D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC_EX build{};build.inputs=Inputs(geometry,dynamic,update);build.destAccelerationStructureData=destination;build.sourceAccelerationStructureData=update?destination:0;build.scratchAccelerationStructureData=scratch;
    NVAPI_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_EX_PARAMS params{};params.version=NVAPI_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_EX_PARAMS_VER;params.pDesc=&build;Check(NvAPI_D3D12_BuildRaytracingAccelerationStructureEx(list,&params),"LSS BLAS build/refit failed.");
}
}
