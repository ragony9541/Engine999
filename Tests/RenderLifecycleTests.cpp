#include "Engine/renderer/D3D12/D3D12Device.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12SwapChain.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/world/Scene.h"
#include <d3d12sdklayers.h>
#include <iostream>
#include <stdexcept>
#include <cstring>

namespace
{
    std::vector<unsigned char> ReadPixels(const e999::D3D12Device& device,
        e999::D3D12CommandContext& context, ID3D12Resource* target)
    {
        context.WaitForGpu();
        const auto desc = target->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT64 bytes = 0;
        device.GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width = bytes;
        buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
        buffer.SampleDesc.Count = 1;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Microsoft::WRL::ComPtr<ID3D12Resource> readback;
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list;
        const auto check = [](HRESULT result)
        { if (FAILED(result)) throw std::runtime_error("Pixel readback failed."); };
        check(device.GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(readback.GetAddressOf())));
        check(device.GetDevice()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(allocator.GetAddressOf())));
        check(device.GetDevice()->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(),
            nullptr, IID_PPV_ARGS(list.GetAddressOf())));
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = target;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        list->ResourceBarrier(1, &barrier);
        D3D12_TEXTURE_COPY_LOCATION from{}, to{};
        from.pResource = target;
        from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.pResource = readback.Get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint = footprint;
        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        list->ResourceBarrier(1, &barrier);
        check(list->Close());
        ID3D12CommandList* lists[] = {list.Get()};
        device.GetCommandQueue()->ExecuteCommandLists(1, lists);
        context.WaitForGpu();
        void* mapped = nullptr;
        D3D12_RANGE range{0, static_cast<SIZE_T>(bytes)};
        check(readback->Map(0, &range, &mapped));
        const size_t rowBytes = static_cast<size_t>(desc.Width) * 4;
        std::vector<unsigned char> pixels(rowBytes * desc.Height);
        for (UINT y = 0; y < desc.Height; ++y)
            std::memcpy(pixels.data() + y * rowBytes,
                static_cast<unsigned char*>(mapped) + footprint.Offset + y * footprint.Footprint.RowPitch, rowBytes);
        D3D12_RANGE written{0, 0};
        readback->Unmap(0, &written);
        return pixels;
    }
}

int main()
{
    HWND window = nullptr;
    try
    {
        std::cout << std::unitbuf;
        // No visible UI; exercise real swap-chain buffers and ResizeBuffers.
        WNDCLASSW cls{};
        cls.lpfnWndProc = DefWindowProcW;
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpszClassName = L"E999LifecycleTest";
        if (!RegisterClassW(&cls)) throw std::runtime_error("Test window registration failed.");
        window = CreateWindowW(cls.lpszClassName, L"Lifecycle test", WS_POPUP,
            0, 0, 320, 180, nullptr, nullptr, cls.hInstance, nullptr);
        if (!window) throw std::runtime_error("Test window creation failed.");
        Microsoft::WRL::ComPtr<ID3D12Debug> debug;
        if (FAILED(D3D12GetDebugInterface(IID_PPV_ARGS(debug.GetAddressOf()))))
            throw std::runtime_error("D3D12 debug layer is required for this test.");
        debug->EnableDebugLayer();
        Microsoft::WRL::ComPtr<ID3D12Debug1> validation;
        if (SUCCEEDED(debug.As(&validation))) validation->SetEnableGPUBasedValidation(TRUE);
        using namespace e999;
        D3D12Device device;
        Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;
        if (FAILED(device.GetDevice()->QueryInterface(IID_PPV_ARGS(messages.GetAddressOf()))))
            throw std::runtime_error("D3D12 info queue unavailable.");
        D3D12SwapChain swap(device, window);
        D3D12Pipeline pipeline(device, 320, 180);
        std::cout << "GPU validation pipeline initialized.\n";
        D3D12CommandContext context(device);
        Scene scene;
        SceneObject object;
        object.mesh = std::make_shared<Mesh>(device, context,
            std::vector<MeshVertex>(CubeMesh::Vertices.begin(), CubeMesh::Vertices.end()),
            std::vector<std::uint16_t>(CubeMesh::Indices.begin(), CubeMesh::Indices.end()));
        object.material.roughness = 0.2f;
        scene.Add(object);
        // Cloth (vertex slot 2 + previous positions in the morph slot) and a toon outline under the debug layer.
        {SceneObject cloth=object;auto deformation=std::make_shared<ClothDeformation>();for(const auto& v:CubeMesh::Vertices){deformation->positions.push_back({v.position[0]*1.1f,v.position[1],v.position[2]});deformation->previous.push_back({v.position[0],v.position[1],v.position[2]});deformation->normals.push_back({v.normal[0],v.normal[1],v.normal[2]});}/* torn: its own index list with the first triangle degenerate */deformation->indices.assign(CubeMesh::Indices.begin(),CubeMesh::Indices.end());deformation->indices[1]=deformation->indices[2]=deformation->indices[0];deformation->topology=1;cloth.cloth=deformation;cloth.transform.position={1.5f,0,0};scene.Add(cloth);
         SceneObject toon=object;toon.material.characterType=4;toon.material.outline=.003f;toon.material.toonFace=true;toon.material.toonHair=true;toon.material.detail=1;toon.material.toonFaceSdf=true;toon.material.heightTexture=std::make_shared<Texture>(device,context,2,2,std::vector<std::uint8_t>{0,0,0,255,255,255,255,255,128,128,128,255,64,64,64,255},TextureColorSpace::Linear);toon.material.faceCenter={-1.5f,0,0,.5f};toon.transform.position={-1.5f,0,0};scene.Add(toon);}
        Camera camera;
        const float clear[4] = {0, 0, 0, 1};
        pipeline.SetGpuProfiling(true);
        const UINT sizes[][2] = {{320,180}, {511,287}, {160,90}, {1,1}, {320,180}};
        for (const auto& size : sizes)
        {
            std::cout << "Validating resize " << size[0] << 'x' << size[1] << ".\n";
            context.WaitForGpu();
            swap.Resize(device, size[0], size[1]);
            pipeline.Resize(size[0], size[1]);
            // Resize must preserve controls rather than rebuilding the pipeline.
            if (!pipeline.IsGpuProfiling() || !pipeline.IsAutoExposureEnabled())
                throw std::runtime_error("Resize lost pipeline settings.");
            for (UINT frame = 0; frame < 12; ++frame)
            {
                swap.SetVsync(frame%4==0);
                pipeline.SetExposureDeltaTime(1.0f / 60);
                pipeline.SetSsaoEnabled(frame % 3 != 0);
                pipeline.SetHalfFog(frame % 2 == 0);
                pipeline.SetHdriEnabled(frame % 2 == 0);
                pipeline.SetTaaEnabled(frame % 4 != 0);
                scene.ObjectAt(0).transform.rotation.y = static_cast<float>(frame) * .05f;
                // Force growth and descriptor changes while another slot is in flight.
                if (frame == 3) scene.Add(object);
                const auto vp = camera.GetViewProjection(static_cast<float>(size[0]) / size[1]);
                context.RenderScene(swap.GetCurrentBackBuffer(), swap.GetCurrentRtv(),
                    clear, pipeline, scene, vp, camera.GetPosition(), true);
                swap.Present();
            }
        }
        context.WaitForGpu();
        pipeline.SetTaaEnabled(false);
        pipeline.SetAutoExposureEnabled(false);
        pipeline.SetExposureEV(0);
        pipeline.SetWindEnabled(false);
        auto* target = swap.GetCurrentBackBuffer();
        const auto vp = camera.GetViewProjection(320.0f / 180);
        for (UINT frame = 0; frame < 8; ++frame)
        {
            scene.ObjectAt(0).transform.rotation.y = frame * .1f;
            context.RenderScene(target, swap.GetCurrentRtv(), clear,
                pipeline, scene, vp, camera.GetPosition(), true);
        }
        const auto asynchronousPixels = ReadPixels(device, context, target);
        // Preserve the synchronous API used by capture and diagnostic programs.
        context.RenderScene(swap.GetCurrentBackBuffer(), swap.GetCurrentRtv(), clear,
            pipeline, scene, vp, camera.GetPosition());
        const auto synchronousPixels = ReadPixels(device, context, target);
        if (asynchronousPixels != synchronousPixels)
            throw std::runtime_error("Asynchronous rendering differs from synchronous rendering.");
        Light cacheLight;
        cacheLight.position={2,3,-2}; cacheLight.range=10; cacheLight.intensity=20;
        const auto cacheLightId=scene.AddLight(cacheLight);
        pipeline.SetFogEnabled(false);
        for (unsigned change=0;change<8;++change)
        {
            pipeline.SetLocalShadowCaching(true);
            context.RenderScene(target,swap.GetCurrentRtv(),clear,pipeline,scene,vp,camera.GetPosition());
            switch (change)
            {
            case 1: scene.ObjectAt(0).transform.position.x+=.35f; break;
            case 2: scene.LightAt(cacheLightId).position.x+=.5f; break;
            case 3: scene.ObjectAt(0).castsShadow=false; break;
            case 4: scene.ObjectAt(0).castsShadow=true; break;
            case 5: scene.ObjectAt(0).material.alphaMasked=true; scene.ObjectAt(0).material.baseColor.w=0; break;
            case 6: scene.ObjectAt(0).material.baseColor.w=1; break;
            case 7: scene.ObjectAt(0).material.doubleSided=true; break;
            }
            context.RenderScene(target,swap.GetCurrentRtv(),clear,pipeline,scene,vp,camera.GetPosition());
            const auto cached=ReadPixels(device,context,target);
            pipeline.SetLocalShadowCaching(false);
            context.RenderScene(target,swap.GetCurrentRtv(),clear,pipeline,scene,vp,camera.GetPosition());
            if (cached!=ReadPixels(device,context,target))
                throw std::runtime_error("Local shadow cache differs after a scene/light/material change.");
        }
        swap.Present();
        context.WaitForGpu();
        for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i)
        {
            SIZE_T bytes = 0;
            messages->GetMessage(i, nullptr, &bytes);
            std::vector<unsigned char> storage(bytes);
            auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
            if (SUCCEEDED(messages->GetMessage(i, message, &bytes)) &&
                (message->Severity == D3D12_MESSAGE_SEVERITY_ERROR ||
                 message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION))
                throw std::runtime_error(message->pDescription);
        }
        std::cout << "Resize, odd/tiny sizes, asynchronous frames, identical pixels, settings and GPU validation passed.\n";
    }
    catch (const std::exception& error)
    {
        if (window) DestroyWindow(window);
        std::cerr << error.what() << '\n';
        return 1;
    }
    DestroyWindow(window);
    return 0;
}
