// Raster frame preparation: the CPU plan (RasterRenderer::PlanVisibility / PlanView), then the D3D12 side:
// timestamps, constant and argument buffers, cloth and particle vertices, light and decal constant uploads.
// D3D12Pipeline::DrawScene, split by pass (D3D12RasterFrame.h holds the frame's shared state).
#include "RasterShader.h"
#include "D3D12Pipeline.h"
#include "D3D12CommandContext.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/world/Scene.h"
#include "Engine/core/Log.h"

#include <DirectXMath.h>
#include <cstddef>
#include <stdexcept>
#include <cstring>
#include <algorithm>
#include <cmath>
#include "D3D12RasterFrame.h"

namespace e999
{
    void D3D12Pipeline::PrepareFrame(RasterFrame& f)
    {
        using namespace DirectX;
        ID3D12Resource* const backBuffer = f.backBuffer;
        const Scene& scene = f.scene;
        auto& commandLimit = f.commandLimit;
        using DrawCommand = RasterFrame::DrawCommand;
        const auto mark = [&](UINT index) { Mark(f, index); };
        const auto transition = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) { Transition(f.list, resource, before, after); };
        PlanVisibility(f);
        CpuMark(f, 0);
        const auto& frameObjects = f.frameObjects;
        auto& retainedMeshes = m_FrameMeshes[m_ActiveFrame];
        retainedMeshes.clear();
        retainedMeshes.reserve(frameObjects.size());
        for (const auto& object : frameObjects) retainedMeshes.push_back(object.mesh);
        PlanView(f);
        const auto targetDesc = backBuffer->GetDesc();
        if (targetDesc.Width != m_Width || targetDesc.Height != m_Height)
            throw std::invalid_argument("Scene target dimensions do not match the HDR buffer.");
        const bool gpuTiming=f.gpuTiming=m_GpuProfiling || m_AutoTiming || (m_DynamicProbeEnabled && m_DynamicProbeFrameBudget>0);
        if (gpuTiming && !m_TimestampHeap)
        {
            D3D12_QUERY_HEAP_DESC query{};
            query.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
            query.Count = 13;
            Check(m_Device->CreateQueryHeap(&query,IID_PPV_ARGS(m_TimestampHeap.GetAddressOf())), "Timestamp heap failed.");
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC buffer{};
            buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            buffer.Width = 13*sizeof(UINT64);
            buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
            buffer.SampleDesc.Count = 1;
            buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,
                nullptr,IID_PPV_ARGS(m_TimestampReadback.GetAddressOf())), "Timestamp readback failed.");
        }
        mark(0);
        f.hdrRtv = m_HdrRtvHeap->GetCPUDescriptorHandleForHeapStart();
        transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        if (m_SsrEnabled) EnsureReflectionTargets();
        PrepareTextureDescriptors(scene);
        m_CurrentMorphs.resize(scene.GetObjects().size());UINT64 objectBytes=0;for(auto& object:scene.GetObjects())objectBytes+=object.skeleton?50176:768;/* 768 + 3 x 256 bones, 256-aligned */
        const UINT shadowPasses = f.shadowPasses;
        const UINT64 requiredBytes = std::max<UINT64>(768, objectBytes * (8 + shadowPasses));
        if (m_ObjectConstantCapacity < requiredBytes)
        {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            heap.CreationNodeMask = heap.VisibleNodeMask = 1;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = requiredBytes;
            desc.Height = 1;
            desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            Check(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(m_ObjectConstants.ReleaseAndGetAddressOf())),
                "Object constant buffer creation failed.");
            const D3D12_RANGE readRange{ 0, 0 };
            void* mapped = nullptr;
            Check(m_ObjectConstants->Map(0, &readRange, &mapped), "Object constant buffer map failed.");
            m_ObjectConstantData = static_cast<unsigned char*>(mapped);
            m_ObjectConstantCapacity = requiredBytes;
        }

        // Cloth (P5) and particle clouds: per-frame vertex streams (RasterRenderer::PackDeformedStreams) in one upload
        // buffer, drawn through vertex slot 2 (previous positions in slot 1, torn cloth's own indices).
        const UINT64 clothBytes = PlanDeformedStreams(frameObjects, m_DeformedStreams);
        m_ClothViews.assign(frameObjects.size(), D3D12_VERTEX_BUFFER_VIEW{});
        m_ClothPreviousViews.assign(frameObjects.size(), D3D12_VERTEX_BUFFER_VIEW{});
        m_ClothIndexViews.assign(frameObjects.size(), D3D12_INDEX_BUFFER_VIEW{});
        if (clothBytes)
        {
            if (m_ClothCapacity < clothBytes)
            {
                D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_UPLOAD; heap.CreationNodeMask = heap.VisibleNodeMask = 1;
                D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width = clothBytes * 2; desc.Height = 1;
                desc.DepthOrArraySize = desc.MipLevels = 1; desc.SampleDesc.Count = 1; desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                Check(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                    IID_PPV_ARGS(m_ClothVertices.ReleaseAndGetAddressOf())), "Cloth vertex buffer creation failed.");
                const D3D12_RANGE none{0, 0}; void* mapped = nullptr;
                Check(m_ClothVertices->Map(0, &none, &mapped), "Cloth vertex buffer map failed.");
                m_ClothVertexData = static_cast<unsigned char*>(mapped);
                m_ClothCapacity = clothBytes * 2;
            }
            PackDeformedStreams(frameObjects, m_DeformedStreams, m_ClothVertexData);
            const auto address = m_ClothVertices->GetGPUVirtualAddress();
            for (size_t i = 0; i < frameObjects.size(); ++i)
            {
                const auto& s = m_DeformedStreams[i];
                if (!s.vertices) continue;
                m_ClothViews[i] = {address + s.offset, s.vertices * 16u, 16};
                m_ClothPreviousViews[i] = {address + s.offset + s.vertices * 16ull, s.vertices * 12u, 12};
                if (s.indices) m_ClothIndexViews[i] = {address + s.offset + s.vertices * 28ull, s.indices * 4u, DXGI_FORMAT_R32_UINT};
            }
        }
        // Per-frame caches for the camera passes (motion, depth prepass, opaque, SSR, glass all use the
        // same jittered view-projection): visibility and the uploaded constants are computed once per
        // object, and unchanged pipeline / table / mesh bindings are skipped.
        f.cameraVisible.assign(frameObjects.size(), -1);
        f.cameraConstants.assign(frameObjects.size(), UINT64_MAX);
        // Bindless material maps: every draw binds the table at object 0's maps (shaders add the object's slot).
        f.materialMaps = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        f.materialMaps.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
        if (m_DrawSignature)
        {
            UINT64 bound = 0;
            for (const auto& object : frameObjects)
                bound += std::max<UINT64>(1, object.mesh ? object.mesh->GetClusters().size() : 0);
            // Four camera passes, four sun cascades, the rain cover map and the local shadow slices.
            commandLimit = bound * (9 + shadowPasses);
            // Each command slot: the 96-byte command in the first part, its 32-byte screen bounds (occlusion cull) in the second.
            const UINT64 bytes = std::max<UINT64>(commandLimit, 64) * (sizeof(DrawCommand) + 32);
            if (m_OcclusionCull) m_OcclusionCull->Reserve(commandLimit, frameObjects.size());
            if (m_DrawCommandCapacity < bytes)
            {
                D3D12_HEAP_PROPERTIES heap{};
                heap.Type = D3D12_HEAP_TYPE_UPLOAD;
                heap.CreationNodeMask = heap.VisibleNodeMask = 1;
                D3D12_RESOURCE_DESC desc{};
                desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                desc.Width = (bytes + bytes / 4) / (sizeof(DrawCommand) + 32) * (sizeof(DrawCommand) + 32);
                desc.Height = 1;
                desc.DepthOrArraySize = desc.MipLevels = 1;
                desc.SampleDesc.Count = 1;
                desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                Check(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(m_DrawCommands.ReleaseAndGetAddressOf())),
                    "Indirect draw buffer creation failed.");
                const D3D12_RANGE none{0, 0};
                void* mapped = nullptr;
                Check(m_DrawCommands->Map(0, &none, &mapped), "Indirect draw buffer map failed.");
                m_DrawCommandData = static_cast<unsigned char*>(mapped);
                m_DrawCommandCapacity = desc.Width;
            }
        }
        void* lightData = nullptr;
        const D3D12_RANGE noRead{0, 0};
        Check(m_LightConstants->Map(0, &noRead, &lightData), "Light constants map failed.");
        std::memcpy(lightData, &f.lightConstants, sizeof(f.lightConstants));
        const D3D12_RANGE lightWritten{0, sizeof(f.lightConstants)};
        m_LightConstants->Unmap(0, &lightWritten);
        void* mapped = nullptr;
        Check(m_DecalConstants[m_ActiveFrame]->Map(0, &noRead, &mapped), "Decal constants map failed.");
        std::memcpy(mapped, &f.projectedDecals, f.ProjectedDecalBytes());
        m_DecalConstants[m_ActiveFrame]->Unmap(0, nullptr);
    }
}
