// D3D11 backend (V4 D3D11 plan step 3): the device comes up on this GPU and every SM 5.0 raster shader
// (bin/Shaders/*_5_0.cso, built from Shaders/raster with E999_D3D11) loads and creates on it.
#include "Engine/renderer/D3D11/D3D11Device.h"
#include "Engine/renderer/raster/RasterShader.h"
#include "Engine/renderer/D3D11/D3D11Context.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Texture.h"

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
        // 3b resources: a mesh (16- and 32-bit indices, an LOD sharing its buffers, morphs) and textures on D3D11.
        e999::D3D11Context context(device);
        std::vector<e999::MeshVertex> vertices(3);
        vertices[1].position[0] = 1; vertices[2].position[1] = 1;
        const e999::Mesh shortIndexed(device, context, vertices, std::vector<std::uint16_t>{0, 1, 2});
        const e999::Mesh large(device, context, vertices, std::vector<std::uint32_t>{0, 1, 2}, {{0, 2, 1}});
        const e999::Mesh lod(large, vertices, {0, 2, 1}, 3);
        if (shortIndexed.Backend() != e999::GraphicsBackend::D3D11 || !shortIndexed.GetD3D11VertexBuffer() || !shortIndexed.GetD3D11IndexBuffer() || shortIndexed.GetIndexFormat() != DXGI_FORMAT_R16_UINT
            || lod.GetD3D11VertexBuffer() != large.GetD3D11VertexBuffer() || lod.GetIndexOffset() != 12 || lod.GetIndexCount() != 3)
            throw std::runtime_error("D3D11 mesh buffers incomplete.");
        e999::Mesh morphed(device, context, vertices, std::vector<std::uint16_t>{0, 1, 2});
        morphed.SetMorphs(device, context, std::vector<e999::MorphVertex>(3));
        if (!morphed.HasMorphs() || !morphed.GetD3D11MorphBuffer() || shortIndexed.GetD3D11MorphBuffer()) throw std::runtime_error("D3D11 morph buffer state wrong.");
        const auto checker = e999::Texture::CreateCheckerboard(device, context);
        if (checker->Backend() != e999::GraphicsBackend::D3D11 || !checker->GetD3D11View() || checker->GetMipCount() != 7 || checker->GetViewFormat() != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)
            throw std::runtime_error("D3D11 texture incomplete.");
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
