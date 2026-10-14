#include "D3D12Device.h"
#include "D3D12Dlss.h"

#include "Engine/core/Log.h"
#include "Engine/core/CrashReport.h"

#include <d3d12sdklayers.h>
#include <stdexcept>
#include <string>

namespace e999
{
    D3D12Device::~D3D12Device(){crash::RegisterDevice(nullptr);if(m_Dlss)m_Dlss->Shutdown();}
    D3D12Device::D3D12Device(bool enableDlss)
    {
        // Breadcrumbs and page-fault data must be enabled before the device exists.
        crash::EnableDred();

#ifdef _DEBUG
        Microsoft::WRL::ComPtr<ID3D12Debug> debug;

        if (SUCCEEDED(D3D12GetDebugInterface(
            IID_PPV_ARGS(debug.GetAddressOf())
        )))
        {
            debug->EnableDebugLayer();
        }
        else
        {
            Log::Info("D3D12 debug layer unavailable.");
        }
#endif

        if(enableDlss){m_Dlss=std::make_unique<D3D12Dlss>();m_Dlss->Initialize();}
        HRESULT result = (m_Dlss?m_Dlss->CreateFactory(0,IID_PPV_ARGS(m_Factory.GetAddressOf())):CreateDXGIFactory2(0,IID_PPV_ARGS(m_Factory.GetAddressOf())));
        if (FAILED(result))
        {
            throw std::runtime_error("DXGI factory creation failed.");
        }

        for (UINT index = 0; ; ++index)
        {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;

            result = m_Factory->EnumAdapterByGpuPreference(
                index,
                DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                IID_PPV_ARGS(adapter.GetAddressOf())
            );

            if (result == DXGI_ERROR_NOT_FOUND)
            {
                break;
            }

            if (FAILED(result))
            {
                throw std::runtime_error("GPU enumeration failed.");
            }

            DXGI_ADAPTER_DESC1 description{};

            if (FAILED(adapter->GetDesc1(&description)))
            {
                throw std::runtime_error("GPU description query failed.");
            }

            if (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
            {
                continue;
            }

            result = m_Dlss?m_Dlss->CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(m_Device.GetAddressOf())):D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(m_Device.GetAddressOf()));
            if (SUCCEEDED(result))
            {
                m_Adapter = adapter;
                crash::RegisterDevice(m_Device.Get());

                char gpuName[512]{};

                const int converted = WideCharToMultiByte(
                    CP_UTF8,
                    0,
                    description.Description,
                    -1,
                    gpuName,
                    sizeof(gpuName),
                    nullptr,
                    nullptr
                );

                if (converted > 0)
                {
                    std::string message = "Selected GPU: ";
                    message += gpuName;

                    Log::Info(message.c_str());
                }
                else
                {
                    Log::Info("Selected GPU: name conversion failed.");
                }

                const auto memoryGiB =
                    description.DedicatedVideoMemory / (1024ULL * 1024ULL * 1024ULL);

                std::string memoryMessage =
                    "Dedicated video memory: "
                    + std::to_string(memoryGiB)
                    + " GiB";

                Log::Info(memoryMessage.c_str());
                Log::Info("D3D12 device created.");
                D3D12_FEATURE_DATA_D3D12_OPTIONS5 options{};
                if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5,&options,sizeof(options))))
                    m_RaytracingTier = options.RaytracingTier;
                Log::Info(m_RaytracingTier >= D3D12_RAYTRACING_TIER_1_1 ? "DXR tier 1.1 supported."
                    : SupportsRaytracing() ? "DXR tier 1.0 supported." : "DXR unavailable; raster rendering remains available.");

                if(m_Dlss)m_Dlss->Attach(m_Device.Get(),description.AdapterLuid);
                D3D12_COMMAND_QUEUE_DESC queueDesc{};
                queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
                queueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
                queueDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
                queueDesc.NodeMask = 0;

                result = m_Device->CreateCommandQueue(
                    &queueDesc,
                    IID_PPV_ARGS(m_CommandQueue.GetAddressOf())
                );

                if (FAILED(result))
                {
                    throw std::runtime_error("Command queue creation failed.");
                }

                Log::Info("D3D12 command queue created.");

                return;
            }
        }

        throw std::runtime_error("No compatible D3D12 GPU found.");
    }
}