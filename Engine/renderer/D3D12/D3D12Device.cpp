#include "D3D12Device.h"
#include "D3D12Dlss.h"

#include "Engine/core/Log.h"
#include "Engine/core/CrashReport.h"

#include <d3d12sdklayers.h>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace e999
{
    D3D12Device::VideoMemory D3D12Device::QueryVideoMemory() const
    {
        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if(!m_Adapter||FAILED(m_Adapter.As(&adapter))||FAILED(adapter->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&info)))return {};
        return {info.CurrentUsage,info.Budget};
    }
    D3D12Device::~D3D12Device(){crash::RegisterDevice(nullptr);if(m_Dlss)m_Dlss->Shutdown();}
    const D3D12Device& D3D12Device::From(const GraphicsDevice& device)
    {
        if(device.Backend()!=GraphicsBackend::D3D12)throw std::invalid_argument("A D3D12 renderer was given a device of another graphics API.");
        return static_cast<const D3D12Device&>(device);
    }
    D3D12Device::D3D12Device(bool enableDlss):D3D12Device(enableDlss,false,false){}

    // Agility SDK 1.721.3-preview (SM 6.10 linear algebra / cooperative vectors) from
    // bin/D3D12Preview through a device factory, so the rest of the process keeps the system
    // runtime. Experimental shader models need Windows Developer Mode.
    bool D3D12Device::CreatePreviewDevice(bool debugLayer)
    {
        constexpr UINT PreviewSdkVersion = 721;
        wchar_t executable[32768]{};
        if(!GetModuleFileNameW(nullptr,executable,32768)){m_NeuralMessage="executable path unavailable";return false;}
        const auto folder=std::filesystem::path(executable).parent_path()/L"D3D12Preview";
        if(!std::filesystem::is_regular_file(folder/L"D3D12Core.dll")){m_NeuralMessage="bin/D3D12Preview/D3D12Core.dll (Agility 1.721.3-preview) is missing";return false;}
        Microsoft::WRL::ComPtr<ID3D12SDKConfiguration1> configuration;
        if(FAILED(D3D12GetInterface(CLSID_D3D12SDKConfiguration,IID_PPV_ARGS(&configuration)))){m_NeuralMessage="ID3D12SDKConfiguration1 unavailable (Windows too old)";return false;}
        Microsoft::WRL::ComPtr<ID3D12DeviceFactory> factory;
        const std::string path=folder.string()+"\\";
        if(FAILED(configuration->CreateDeviceFactory(PreviewSdkVersion,path.c_str(),IID_PPV_ARGS(&factory)))){m_NeuralMessage="the Agility 1.721.3-preview runtime did not load";return false;}
        const UUID experimental=D3D12ExperimentalShaderModels;
        if(FAILED(factory->EnableExperimentalFeatures(1,&experimental,nullptr,nullptr))){m_NeuralMessage="experimental shader models refused (turn on Windows Developer Mode)";return false;}
        if(debugLayer){Microsoft::WRL::ComPtr<ID3D12Debug> debug;if(SUCCEEDED(factory->GetConfigurationInterface(CLSID_D3D12Debug,IID_PPV_ARGS(&debug))))debug->EnableDebugLayer();}
        for(UINT index=0;;++index)
        {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
            const HRESULT result=m_Factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(adapter.GetAddressOf()));
            if(result==DXGI_ERROR_NOT_FOUND)break;
            if(FAILED(result))break;
            DXGI_ADAPTER_DESC1 description{};
            if(FAILED(adapter->GetDesc1(&description))||(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))continue;
            if(SUCCEEDED(factory->CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(m_Device.GetAddressOf()))))
            {
                m_Adapter=adapter;m_NeuralPreview=true;
                Log::Info("D3D12 device created on the Agility 1.721.3-preview runtime (experimental shader models, RTX Neural Shading).");
                FinishDevice(description);
                return true;
            }
        }
        m_NeuralMessage="the preview runtime could not create a device on this GPU";
        return false;
    }

    void D3D12Device::FinishDevice(const DXGI_ADAPTER_DESC1& description)
    {
        crash::RegisterDevice(m_Device.Get());
        char gpuName[512]{};
        const int converted=WideCharToMultiByte(CP_UTF8,0,description.Description,-1,gpuName,sizeof(gpuName),nullptr,nullptr);
        if(converted>0){std::string message="Selected GPU: ";message+=gpuName;Log::Info(message.c_str());}
        else Log::Info("Selected GPU: name conversion failed.");
        const auto memoryGiB=description.DedicatedVideoMemory/(1024ULL*1024ULL*1024ULL);
        std::string memoryMessage="Dedicated video memory: "+std::to_string(memoryGiB)+" GiB";
        Log::Info(memoryMessage.c_str());
        Log::Info("D3D12 device created.");
        m_AdapterInfo.vendorId=description.VendorId;m_AdapterInfo.deviceId=description.DeviceId;m_AdapterInfo.dedicatedBytes=description.DedicatedVideoMemory;
        m_AdapterInfo.sharedBytes=description.SharedSystemMemory;m_AdapterInfo.luid=(std::uint64_t(std::uint32_t(description.AdapterLuid.HighPart))<<32)|description.AdapterLuid.LowPart;if(converted>0)m_AdapterInfo.name=gpuName;
        D3D12_FEATURE_DATA_ARCHITECTURE architecture{};
        if(SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE,&architecture,sizeof(architecture))))m_AdapterInfo.uma=architecture.UMA!=FALSE;
        D3D12_FEATURE_DATA_D3D12_OPTIONS5 options{};
        if(SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5,&options,sizeof(options))))m_RaytracingTier=options.RaytracingTier;
        Log::Info(m_RaytracingTier>=D3D12_RAYTRACING_TIER_1_1?"DXR tier 1.1 supported."
            :SupportsRaytracing()?"DXR tier 1.0 supported.":"DXR unavailable; raster rendering remains available.");
        if(m_Dlss)m_Dlss->Attach(m_Device.Get(),description.AdapterLuid);
        D3D12_COMMAND_QUEUE_DESC queueDesc{};
        queueDesc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
        queueDesc.Priority=D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        if(FAILED(m_Device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(m_CommandQueue.GetAddressOf()))))throw std::runtime_error("Command queue creation failed.");
        Log::Info("D3D12 command queue created.");
    }

    D3D12Device::D3D12Device(bool enableDlss,bool neuralPreview,bool debugLayer)
    {
        // Breadcrumbs and page-fault data must be enabled before the device exists.
        crash::EnableDred();

#ifdef _DEBUG
        Microsoft::WRL::ComPtr<ID3D12Debug> debug;
        if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(debug.GetAddressOf()))))debug->EnableDebugLayer();
        else Log::Info("D3D12 debug layer unavailable.");
#endif

        if(neuralPreview)enableDlss=false; // Streamline wraps D3D12CreateDevice; the preview runtime does not go through it
        if(enableDlss){m_Dlss=std::make_unique<D3D12Dlss>();m_Dlss->Initialize();}
        HRESULT result=(m_Dlss?m_Dlss->CreateFactory(0,IID_PPV_ARGS(m_Factory.GetAddressOf())):CreateDXGIFactory2(0,IID_PPV_ARGS(m_Factory.GetAddressOf())));
        if(FAILED(result))throw std::runtime_error("DXGI factory creation failed.");
        if(neuralPreview)
        {
            if(CreatePreviewDevice(debugLayer))return;
            Log::Info(("RTX Neural Shading unavailable: "+m_NeuralMessage+". Using the system D3D12 runtime.").c_str());
        }

        for(UINT index=0;;++index)
        {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
            result=m_Factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(adapter.GetAddressOf()));
            if(result==DXGI_ERROR_NOT_FOUND)break;
            if(FAILED(result))throw std::runtime_error("GPU enumeration failed.");
            DXGI_ADAPTER_DESC1 description{};
            if(FAILED(adapter->GetDesc1(&description)))throw std::runtime_error("GPU description query failed.");
            if(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)continue;
            result=m_Dlss?m_Dlss->CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(m_Device.GetAddressOf())):D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(m_Device.GetAddressOf()));
            if(SUCCEEDED(result))
            {
                m_Adapter=adapter;
                FinishDevice(description);
                return;
            }
        }

        throw std::runtime_error("No compatible D3D12 GPU found.");
    }
}
