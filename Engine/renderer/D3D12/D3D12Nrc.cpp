#include "D3D12Nrc.h"
#include "Engine/core/Log.h"
#include <stdexcept>
#include <string>
#include <cstring>
#include <filesystem>
#include <mutex>
#if E999_NRC
#include <NrcD3d12.h>
namespace {
std::mutex sdkMutex;
unsigned sdkUsers=0;
HMODULE sdkLibrary=nullptr;
void Check(nrc::Status status,const char* operation){if(status!=nrc::Status::OK)throw std::runtime_error(std::string("NRC ")+operation+" failed (SDK status "+std::to_string(int(status))+").");}
void Logger(const char* message,nrc::LogLevel){e999::Log::Info(message);}
}
#endif
namespace e999 {
struct D3D12Nrc::Impl {
#if E999_NRC
    nrc::d3d12::Context* context=nullptr;
    nrc::ContextSettings settings;
    unsigned iterations=4;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> constants;
    std::uint64_t frames=0;
    bool begun=false;
#endif
};
D3D12Nrc::D3D12Nrc(ID3D12Device* device):m_Impl(std::make_unique<Impl>()){
#if E999_NRC
    std::lock_guard<std::mutex> lock(sdkMutex);
    if(!sdkUsers){
        wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);
        auto directory=std::filesystem::path(executable).parent_path().wstring();
        if(!sdkLibrary)sdkLibrary=LoadLibraryExW((std::filesystem::path(directory)/L"NRC_D3D12.dll").c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if(!sdkLibrary)throw std::runtime_error("NRC_D3D12.dll or its dependencies are missing.");
        nrc::GlobalSettings settings;settings.loggerFn=Logger;settings.maxNumFramesInFlight=2;settings.depsDirectoryPath=directory.c_str();
        Check(nrc::d3d12::Initialize(settings),"Initialize");
    }
    Microsoft::WRL::ComPtr<ID3D12Device5> native;
    if(FAILED(device->QueryInterface(IID_PPV_ARGS(&native)))){if(!sdkUsers)nrc::d3d12::Shutdown();throw std::runtime_error("NRC requires ID3D12Device5.");}
    auto status=nrc::d3d12::Context::Create(native.Get(),m_Impl->context);
    if(status!=nrc::Status::OK){if(!sdkUsers)nrc::d3d12::Shutdown();Check(status,"Create");}
    ++sdkUsers;
#else
    (void)device;throw std::runtime_error("NRC is disabled in this build (E999_NRC=OFF).");
#endif
}
D3D12Nrc::~D3D12Nrc(){
#if E999_NRC
    std::lock_guard<std::mutex> lock(sdkMutex);
    if(m_Impl->context){nrc::d3d12::Context::Destroy(*m_Impl->context);if(!--sdkUsers)nrc::d3d12::Shutdown();}
#endif
}
void D3D12Nrc::Configure(unsigned width,unsigned height,unsigned bounces,float bounds,unsigned iterations){
#if E999_NRC
    auto& p=*m_Impl;nrc::ContextSettings settings;settings.includeDirectLighting=true;
    settings.sceneBoundsMin={-bounds,-bounds,-bounds};settings.sceneBoundsMax={bounds,bounds,bounds};
    settings.frameDimensions={width,height};settings.trainingDimensions=nrc::ComputeIdealTrainingDimensions(settings.frameDimensions,iterations);
    settings.maxPathVertices=bounces;settings.smallestResolvableFeatureSize=.01f;
    if(settings==p.settings&&iterations==p.iterations)return;
    Check(p.context->Configure(settings),"Configure");
    for(auto& buffer:p.constants)if(!buffer){D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=256;desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if(FAILED(p.context->GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&buffer))))throw std::runtime_error("NRC constants allocation failed.");}
    p.settings=settings;p.iterations=iterations;
#else
    (void)width;(void)height;(void)bounces;(void)bounds;(void)iterations;
#endif
}
void D3D12Nrc::Begin(ID3D12GraphicsCommandList* list,unsigned slot,float threshold,float learningRate){
#if E999_NRC
    auto& p=*m_Impl;Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> native;if(FAILED(list->QueryInterface(IID_PPV_ARGS(&native))))throw std::runtime_error("NRC command list version unavailable.");
    nrc::FrameSettings settings;settings.skipDeltaVertices=true;settings.numTrainingIterations=p.iterations;settings.terminationHeuristicThreshold=settings.trainingTerminationHeuristicThreshold=threshold;settings.learningRate=learningRate;
    Check(p.context->BeginFrame(native.Get(),settings),"BeginFrame");NrcConstants constants{};Check(p.context->PopulateShaderConstants(constants),"PopulateShaderConstants");
    void* mapped=nullptr;D3D12_RANGE none{0,0};if(FAILED(p.constants.at(slot)->Map(0,&none,&mapped)))throw std::runtime_error("NRC constants map failed.");std::memcpy(mapped,&constants,sizeof(constants));p.constants[slot]->Unmap(0,nullptr);p.begun=true;
#endif
}
void D3D12Nrc::Bind(ID3D12GraphicsCommandList* list,unsigned slot){
#if E999_NRC
    const auto& buffers=*m_Impl->context->GetBuffers();const nrc::BufferIdx ids[]={nrc::BufferIdx::QueryPathInfo,nrc::BufferIdx::TrainingPathInfo,nrc::BufferIdx::TrainingPathVertices,nrc::BufferIdx::QueryRadianceParams,nrc::BufferIdx::Counter,nrc::BufferIdx::QueryRadiance};
    for(unsigned i=0;i<6;++i)list->SetComputeRootUnorderedAccessView(16+i,buffers[ids[i]].resource->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(22,m_Impl->constants.at(slot)->GetGPUVirtualAddress());
#endif
}
void D3D12Nrc::QueryAndTrain(ID3D12GraphicsCommandList* list){
#if E999_NRC
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> native;list->QueryInterface(IID_PPV_ARGS(&native));Check(m_Impl->context->QueryAndTrain(native.Get(),nullptr),"QueryAndTrain");++m_Impl->frames;
#endif
}
void D3D12Nrc::End(ID3D12CommandQueue* queue){
#if E999_NRC
    if(m_Impl->begun){Check(m_Impl->context->EndFrame(queue),"EndFrame");m_Impl->begun=false;}
#endif
}
void D3D12Nrc::Reset(){
#if E999_NRC
    if(!m_Impl->settings.frameDimensions.x)return;
    auto settings=m_Impl->settings;settings.requestReset=true;Check(m_Impl->context->Configure(settings),"Reset");
#endif
}
unsigned D3D12Nrc::TrainingWidth()const{
#if E999_NRC
    return m_Impl->settings.trainingDimensions.x;
#else
    return 0;
#endif
}
unsigned D3D12Nrc::TrainingHeight()const{
#if E999_NRC
    return m_Impl->settings.trainingDimensions.y;
#else
    return 0;
#endif
}
ID3D12Resource* D3D12Nrc::Counters()const{
#if E999_NRC
    return (*m_Impl->context->GetBuffers())[nrc::BufferIdx::Counter].resource;
#else
    return nullptr;
#endif
}
std::uint64_t D3D12Nrc::Frames()const{
#if E999_NRC
    return m_Impl->frames;
#else
    return 0;
#endif
}
ID3D12Resource* D3D12Nrc::QueryPaths()const{
#if E999_NRC
    return (*m_Impl->context->GetBuffers())[nrc::BufferIdx::QueryPathInfo].resource;
#else
    return nullptr;
#endif
}
}
