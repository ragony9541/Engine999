#include "GraphicsDeviceFactory.h"
#include "Engine/renderer/D3D11/D3D11Device.h"
#include "Engine/renderer/D3D12/D3D12Device.h"
#include "Engine/core/Log.h"
#include <cwctype>
#include <stdexcept>

namespace e999
{
    namespace
    {
        std::wstring RequestedApi()
        {
            wchar_t value[16]{};
            const DWORD length = GetEnvironmentVariableW(L"E999_GRAPHICS_API", value, 16);
            std::wstring api = length > 0 && length < 16 ? std::wstring(value, length) : std::wstring();
            for (auto& c : api) c = wchar_t(std::towlower(c));
            return api;
        }
    }

    bool GraphicsApiForcedD3D11() { return RequestedApi() == L"d3d11"; }

    std::unique_ptr<GraphicsDevice> CreateGraphicsDevice(const GraphicsDeviceOptions& options, std::string* note)
    {
        if (note) note->clear();
        const auto api = RequestedApi();
        if (api == L"d3d11")
        {
            auto device = std::make_unique<D3D11Device>(options.debugLayer);
            if (note) *note = "D3D11 renderer (E999_GRAPHICS_API=d3d11).";
            Log::Info("Graphics API: D3D11 (forced by E999_GRAPHICS_API).");
            return device;
        }
        try
        {
            return std::make_unique<D3D12Device>(options.dlss, options.neuralPreview, options.debugLayer);
        }
        catch (const std::exception& error)
        {
            if (api == L"d3d12") throw;
            const std::string reason = error.what();
            try
            {
                auto device = std::make_unique<D3D11Device>(false);
                const std::string message = "D3D12 unavailable (" + reason + "); running on the D3D11 renderer.";
                Log::Info(message.c_str());
                if (note) *note = message;
                return device;
            }
            catch (const std::exception&)
            {
                throw std::runtime_error(reason);
            }
        }
    }
}
