// D3D11 backend (V4 D3D11 plan step 3): the device comes up on this GPU and every SM 5.0 raster shader
// (bin/Shaders/*_5_0.cso, built from Shaders/raster with E999_D3D11) loads and creates on it.
#include "Engine/renderer/D3D11/D3D11Device.h"
#include "Engine/renderer/raster/RasterShader.h"

#include <filesystem>
#include <iostream>
#include <string>

int main()
{
    try
    {
        e999::D3D11Device device;
        if (device.Backend() != e999::GraphicsBackend::D3D11 || !device.GetDevice() || !device.GetContext())
            throw std::runtime_error("D3D11 device incomplete.");
        if (device.GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0) throw std::runtime_error("Feature level below 11_0.");
        wchar_t executable[32768]{};
        GetModuleFileNameW(nullptr, executable, 32768);
        const auto shaders = std::filesystem::path(executable).parent_path() / L"Shaders";
        unsigned count = 0;
        for (const auto& file : std::filesystem::directory_iterator(shaders))
        {
            const auto name = file.path().stem().string(); // <shader>_<entry>_<stage>_5_0
            if (file.path().extension() != ".cso" || name.size() < 11 || name.compare(name.size() - 4, 4, "_5_0") != 0) continue;
            const auto stageAt = name.rfind('_', name.size() - 5);
            const auto entryAt = name.find('_');
            if (stageAt == std::string::npos || entryAt == std::string::npos || entryAt >= stageAt)
                throw std::runtime_error("Unexpected shader file name: " + name);
            const std::string shader = name.substr(0, entryAt), entry = name.substr(entryAt + 1, stageAt - entryAt - 1), target = name.substr(stageAt + 1);
            const auto blob = e999::LoadRasterShader(shaders / (shader + ".hlsl"), entry.c_str(), target.c_str());
            HRESULT result = E_FAIL;
            Microsoft::WRL::ComPtr<ID3D11DeviceChild> created;
            if (target == "vs_5_0") result = device.GetDevice()->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, reinterpret_cast<ID3D11VertexShader**>(created.GetAddressOf()));
            else if (target == "ps_5_0") result = device.GetDevice()->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, reinterpret_cast<ID3D11PixelShader**>(created.GetAddressOf()));
            else if (target == "cs_5_0") result = device.GetDevice()->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, reinterpret_cast<ID3D11ComputeShader**>(created.GetAddressOf()));
            else throw std::runtime_error("Unknown shader stage: " + name);
            if (FAILED(result)) throw std::runtime_error("D3D11 rejected shader " + name);
            ++count;
        }
        if (count < 38) throw std::runtime_error("Only " + std::to_string(count) + " SM 5.0 raster shaders found (expected 38 or more).");
        std::cout << "D3D11BackendTests passed (" << device.Adapter().name << ", " << count << " shaders)" << std::endl;
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "D3D11BackendTests failed: " << error.what() << std::endl;
        return 1;
    }
}
