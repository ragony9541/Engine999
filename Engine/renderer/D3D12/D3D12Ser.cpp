#include "D3D12Ser.h"
#include "D3D12Omm.h"
#include "D3D12Lss.h"
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <nvapi.h>
#include <nvShaderExtnEnums.h>
#include <filesystem>
#include <stdexcept>
#include <vector>
#include <cstring>
#include <mutex>
namespace e999 {
namespace {
void Check(HRESULT result,const char* operation){if(FAILED(result))throw std::runtime_error(operation);}
std::mutex serCreation;
}
bool D3D12Ser::Supported(ID3D12Device* device){
    if(NvAPI_Initialize()!=NVAPI_OK)return false;
    NVAPI_D3D12_RAYTRACING_THREAD_REORDERING_CAPS caps{};
    bool opcode=false;
    return NvAPI_D3D12_GetRaytracingCaps(device,NVAPI_D3D12_RAYTRACING_CAPS_TYPE_THREAD_REORDERING,&caps,sizeof(caps))==NVAPI_OK&&
        (caps&NVAPI_D3D12_RAYTRACING_THREAD_REORDERING_CAP_STANDARD)&&
        NvAPI_D3D12_IsNvShaderExtnOpCodeSupported(device,NV_EXTN_OP_HIT_OBJECT_REORDER_THREAD,&opcode)==NVAPI_OK&&opcode;
}
D3D12Ser::D3D12Ser(ID3D12Device* device,ID3DBlob* baseRoot,bool omm):m_Omm(omm){
    if(!Supported(device))throw std::runtime_error("Native SER is not supported by this GPU/driver.");
    Check(device->QueryInterface(IID_PPV_ARGS(&m_Device)),"SER requires ID3D12Device5.");
    Microsoft::WRL::ComPtr<ID3D12RootSignatureDeserializer> parser;
    Check(D3D12CreateRootSignatureDeserializer(baseRoot->GetBufferPointer(),baseRoot->GetBufferSize(),IID_PPV_ARGS(&parser)),"SER root parsing failed.");
    const auto& base=*parser->GetRootSignatureDesc();m_ExtensionRoot=base.NumParameters;std::vector<D3D12_ROOT_PARAMETER> parameters(base.pParameters,base.pParameters+base.NumParameters);
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,3,0};D3D12_ROOT_PARAMETER extension{};extension.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;extension.DescriptorTable={1,&range};parameters.push_back(extension);
    D3D12_ROOT_SIGNATURE_DESC desc=base;desc.NumParameters=UINT(parameters.size());desc.pParameters=parameters.data();
    Microsoft::WRL::ComPtr<ID3DBlob> serialized,errors;Check(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&errors),"SER root serialization failed.");
    Check(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&m_Root)),"SER root creation failed.");Load(0);
}
void D3D12Ser::Load(unsigned variant){
    if(variant>=m_States.size())throw std::invalid_argument("Invalid SER tracing variant.");if(m_States[variant])return;
    OmmPipelineScope pipelineScope(m_Device.Get(),m_Omm,D3D12Lss::Supported(m_Device.Get()));
    wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);const wchar_t* names[]={L"PureRtSer.cso",L"PureRtNrcSer.cso",L"PureRtSharcSer.cso"};
    Microsoft::WRL::ComPtr<ID3DBlob> code;Check(D3DReadFileToBlob((std::filesystem::path(executable).parent_path()/L"Shaders"/names[variant]).c_str(),&code),"SER shader library missing.");
    D3D12_EXPORT_DESC shader{L"SerMain"};D3D12_DXIL_LIBRARY_DESC library{{code->GetBufferPointer(),code->GetBufferSize()},1,&shader};
    D3D12_GLOBAL_ROOT_SIGNATURE root{m_Root.Get()};D3D12_RAYTRACING_SHADER_CONFIG shaderConfig{0,8};D3D12_RAYTRACING_PIPELINE_CONFIG pipelineConfig{1};
    D3D12_STATE_SUBOBJECT objects[]={{D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY,&library},{D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE,&root},{D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG,&shaderConfig},{D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG,&pipelineConfig}};
    D3D12_STATE_OBJECT_DESC desc{D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE,4,objects};Microsoft::WRL::ComPtr<ID3D12StateObject> state;
    {
        std::lock_guard<std::mutex> lock(serCreation);
        if(NvAPI_D3D12_SetNvShaderExtnSlotSpaceLocalThread(m_Device.Get(),0,3)!=NVAPI_OK)throw std::runtime_error("SER shader extension registration failed.");
        const auto result=m_Device->CreateStateObject(&desc,IID_PPV_ARGS(&state));
        NvAPI_D3D12_SetNvShaderExtnSlotSpaceLocalThread(m_Device.Get(),~0u,0);
        Check(result,"SER raygeneration state creation failed.");
    }
    Microsoft::WRL::ComPtr<ID3D12StateObjectProperties> properties;Check(state.As(&properties),"SER shader identifier unavailable.");const auto* identifier=properties->GetShaderIdentifier(L"SerMain");if(!identifier)throw std::runtime_error("SER raygeneration identifier missing.");
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=64;buffer.Height=1;buffer.DepthOrArraySize=1;buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    Microsoft::WRL::ComPtr<ID3D12Resource> record;Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&record)),"SER shader table allocation failed.");
    void* mapped=nullptr;D3D12_RANGE none{0,0};Check(record->Map(0,&none,&mapped),"SER shader table map failed.");std::memcpy(mapped,identifier,D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES);record->Unmap(0,nullptr);m_Records[variant]=std::move(record);m_States[variant]=std::move(state);
}
void D3D12Ser::Record(ID3D12GraphicsCommandList* list,unsigned variant,D3D12_GPU_DESCRIPTOR_HANDLE extension,UINT width,UINT height){
    Load(variant);Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> native;Check(list->QueryInterface(IID_PPV_ARGS(&native)),"SER command list unavailable.");
    list->SetComputeRootDescriptorTable(m_ExtensionRoot,extension);native->SetPipelineState1(m_States[variant].Get());D3D12_DISPATCH_RAYS_DESC dispatch{};dispatch.RayGenerationShaderRecord={m_Records[variant]->GetGPUVirtualAddress(),D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES};dispatch.Width=width;dispatch.Height=height;dispatch.Depth=1;native->DispatchRays(&dispatch);++m_Dispatches;
}
}
