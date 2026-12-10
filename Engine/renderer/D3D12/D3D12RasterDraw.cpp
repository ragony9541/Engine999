// Raster draw helpers: visibility, object constants, per-draw and indirect (GPU-culled) drawing.
// D3D12Pipeline::DrawScene, split by pass (D3D12RasterFrame.h holds the frame's shared state).
#include "RasterShader.h"
#include "D3D12Pipeline.h"
#include "D3D12CommandContext.h"
#include "Engine/renderer/scene/Visibility.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/world/Scene.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/core/Log.h"
#include "Engine/core/Parallel.h"

#include <DirectXMath.h>
#include <d3dcompiler.h>
#include <cstddef>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <functional>
#include <sstream>
#include <iomanip>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include "D3D12RasterFrame.h"

namespace e999
{
    void D3D12Pipeline::Mark(RasterFrame& f, UINT index)
    {
        using namespace DirectX;
        ID3D12GraphicsCommandList* const list = f.list;
        const bool gpuTiming = f.gpuTiming;
        if (gpuTiming) list->EndQuery(m_TimestampHeap.Get(),D3D12_QUERY_TYPE_TIMESTAMP,index);
    }

    void D3D12Pipeline::Transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER change{};
        change.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        change.Transition.pResource = resource;
        change.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        change.Transition.StateBefore = before;
        change.Transition.StateAfter = after;
        list->ResourceBarrier(1, &change);
    }

    void D3D12Pipeline::ResetBindings(RasterFrame& f)
    {
        using namespace DirectX;
        auto& boundState = f.boundState;
        auto& boundMaterial = f.boundMaterial;
        auto& boundReflection = f.boundReflection;
        auto& boundConstants = f.boundConstants;
        auto& boundMesh = f.boundMesh;
        boundState = nullptr; boundMaterial = boundReflection = boundConstants = 0; boundMesh = nullptr;
    }

    bool D3D12Pipeline::Visible(RasterFrame& f, const SceneObject& object, size_t objectIndex, DirectX::CXMMATRIX objectToClip)
    {
        using namespace DirectX;
        auto& hidden = f.hidden;
        bool& cameraPass = f.cameraPass;
        auto& cameraVisible = f.cameraVisible;
        if (cameraPass && cameraVisible[objectIndex] >= 0) return cameraVisible[objectIndex] != 0;
        bool result = true;
        if (cameraPass && !object.skeleton && !object.cloth && !object.particles && hidden[objectIndex]) result = false;
        else if (m_FrustumCulling && !object.skeleton && !object.cloth && !object.particles && !object.mesh->IsVisible(objectToClip,
            m_WindEnabled ? object.material.windStrength : 0.0f)) result = false;
        if (cameraPass) cameraVisible[objectIndex] = result ? 1 : 0;
        return result;
    }

    bool D3D12Pipeline::ObjectProbeOf(const SceneObject& object) const
    {
        return m_Environment.IsLocalEnabled() && object.reflectionProbe>=0
            && static_cast<size_t>(object.reflectionProbe)<m_ObjectProbes.size() && m_ObjectProbes[object.reflectionProbe] != nullptr;
    }

    D3D12_GPU_DESCRIPTOR_HANDLE D3D12Pipeline::ReflectionTable(RasterFrame& f, const SceneObject& object)
    {
        using namespace DirectX;
        const auto& frameObjects = f.frameObjects;
        const auto objectProbeOf = [&](const SceneObject& object) { return ObjectProbeOf(object); };
        auto handle=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        handle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*(objectProbeOf(object) ? 11+frameObjects.size()*MaterialDescriptors+object.reflectionProbe*3 : 1);
        return handle;
    }

    UINT64 D3D12Pipeline::WriteConstants(RasterFrame& f, const SceneObject& object, size_t objectIndex, const DirectX::XMMATRIX& objectWorld,
        const DirectX::XMMATRIX& objectToClip)
    {
        // Writes one object's constants and returns their GPU address (safe for different objects in parallel).
        const UINT64 constantOffset=f.constantCursor.fetch_add(object.skeleton?SkinnedObjectConstantBytes:ObjectConstantBytes);
        WriteObjectConstants(f, object, objectIndex, objectWorld, objectToClip, m_ClothViews[objectIndex].SizeInBytes != 0, ObjectProbeOf(object),
            static_cast<unsigned>(objectIndex*MaterialDescriptors), true, m_ObjectConstantData+constantOffset);
        return m_ObjectConstants->GetGPUVirtualAddress() + constantOffset;
    }

    UINT64 D3D12Pipeline::ObjectConstants(RasterFrame& f, const SceneObject& object, size_t objectIndex, const DirectX::XMMATRIX& objectWorld,
        const DirectX::XMMATRIX& objectToClip)
    {
        using namespace DirectX;
        bool& cameraPass = f.cameraPass;
        auto& cameraConstants = f.cameraConstants;
        const auto writeConstants = [&](const SceneObject& object, size_t objectIndex, const XMMATRIX& objectWorld, const XMMATRIX& objectToClip) { return WriteConstants(f, object, objectIndex, objectWorld, objectToClip); };
        // Camera passes share one constant record per object.
        if (!cameraPass) return writeConstants(object, objectIndex, objectWorld, objectToClip);
        UINT64& cached = cameraConstants[objectIndex];
        if (cached == UINT64_MAX) cached = writeConstants(object, objectIndex, objectWorld, objectToClip);
        return cached;
    }

    void D3D12Pipeline::DrawObject(RasterFrame& f, const SceneObject& object, DirectX::CXMMATRIX cameraViewProjection,
        ID3D12PipelineState* state, D3D12_GPU_DESCRIPTOR_HANDLE materialTable)
    {
        using namespace DirectX;
        ID3D12GraphicsCommandList* const list = f.list;
        const auto& frameObjects = f.frameObjects;
        auto& frameWorlds = f.frameWorlds;
        auto& boundState = f.boundState;
        auto& boundMaterial = f.boundMaterial;
        auto& boundReflection = f.boundReflection;
        auto& boundConstants = f.boundConstants;
        auto& boundMesh = f.boundMesh;
        const auto materialMaps = f.materialMaps;
        const auto visible = [&](const SceneObject& object, size_t objectIndex, CXMMATRIX objectToClip) { return Visible(f, object, objectIndex, objectToClip); };
        const auto reflectionTable = [&](const SceneObject& object) { return ReflectionTable(f, object); };
        const auto objectConstants = [&](const SceneObject& object, size_t objectIndex, const XMMATRIX& objectWorld, const XMMATRIX& objectToClip) { return ObjectConstants(f, object, objectIndex, objectWorld, objectToClip); };
    // state / material: pipeline and material table for this draw (null state keeps the current one;
    // any material handle binds the shared bindless table).
        if (!object.mesh)
            throw std::invalid_argument("Scene object requires a mesh.");
        const size_t objectIndex = static_cast<size_t>(&object - frameObjects.data());
        const auto objectWorld = XMLoadFloat4x4(&frameWorlds[objectIndex]);
        const auto objectToClip = objectWorld*cameraViewProjection;
        if (!visible(object, objectIndex, objectToClip))
        {
            ++m_CulledCount;
            return;
        }
        ++m_DrawCount;
        if (state && state != boundState) { list->SetPipelineState(state); boundState = state; }
        if (materialTable.ptr && materialMaps.ptr != boundMaterial) { list->SetGraphicsRootDescriptorTable(2, materialMaps); boundMaterial = materialMaps.ptr; }
        const auto reflectionHandle = reflectionTable(object);
        if (reflectionHandle.ptr != boundReflection) { list->SetGraphicsRootDescriptorTable(3,reflectionHandle); boundReflection = reflectionHandle.ptr; }
        const UINT64 address = objectConstants(object, objectIndex, objectWorld, objectToClip);
        if (address != boundConstants) { list->SetGraphicsRootConstantBufferView(0, address); boundConstants = address; }
        const bool clothDraw = m_ClothViews[objectIndex].SizeInBytes != 0;
        if (object.mesh.get() != boundMesh || clothDraw)
        {
            const D3D12_VERTEX_BUFFER_VIEW vertices[]={object.mesh->GetVertexView(),clothDraw?m_ClothPreviousViews[objectIndex]:object.mesh->GetMorphView(),clothDraw?m_ClothViews[objectIndex]:object.mesh->GetVertexView()};
            const auto indices = clothDraw && m_ClothIndexViews[objectIndex].SizeInBytes ? m_ClothIndexViews[objectIndex] : object.mesh->GetIndexView();
            list->IASetVertexBuffers(0, 3, vertices);
            list->IASetIndexBuffer(&indices);
            boundMesh = clothDraw ? nullptr : object.mesh.get();
        }
        // Particle clouds draw through the per-frame stream above (none = nothing to draw).
        if (object.particles && !clothDraw) return;
        const auto& clusters = object.mesh->GetClusters();
        if (clusters.empty() || object.skeleton || clothDraw || !m_FrustumCulling)
        {
            list->DrawIndexedInstanced(object.mesh->GetIndexCount(), 1, 0, 0, 0);
            return;
        }
        // Large static meshes: draw only the visible clusters, merging consecutive ones.
        const float windStrength = m_WindEnabled ? object.material.windStrength : 0.0f;
        UINT first = 0, count = 0;
        for (const auto& cluster : clusters)
        {
            if (!object.mesh->IsClusterVisible(cluster, objectToClip, windStrength)) continue;
            if (count && first + count == cluster.firstIndex) { count += cluster.indexCount; continue; }
            if (count) list->DrawIndexedInstanced(count, 1, first, 0, 0);
            first = cluster.firstIndex; count = cluster.indexCount;
        }
        if (count) list->DrawIndexedInstanced(count, 1, first, 0, 0);
    }

    void D3D12Pipeline::ScreenBox(const DirectX::XMFLOAT3& low, const DirectX::XMFLOAT3& high, DirectX::CXMMATRIX toClip, bool keep,
        UINT width, UINT height, DirectX::XMFLOAT4* out) const
    {
        using namespace DirectX;
    // Screen box (pixels) and nearest depth of a local box for the GPU occlusion cull; y of the second value = 1
    // keeps the draw (deforming meshes, boxes crossing the near plane).
        out[0] = {}; out[1] = {0, 1, 0, 0};
        if (keep) return;
        float x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX, nearest = FLT_MAX;
        for (unsigned corner = 0; corner < 8; ++corner)
        {
            XMFLOAT4 p;
            XMStoreFloat4(&p, XMVector4Transform(XMVectorSet(corner&1 ? high.x : low.x, corner&2 ? high.y : low.y, corner&4 ? high.z : low.z, 1), toClip));
            if (!(p.w > 1e-4f)) return;
            const float x = (p.x/p.w*.5f+.5f)*width, y = (-p.y/p.w*.5f+.5f)*height, z = p.z/p.w;
            x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); nearest = std::min(nearest, z);
        }
        if (!(nearest >= 0) || !std::isfinite(x0 + x1 + y0 + y1)) return;
        out[0] = {x0, y0, x1, y1}; out[1] = {nearest, 0, 0, 0};
    }

    bool D3D12Pipeline::DrawIndirect(RasterFrame& f, DirectX::CXMMATRIX cameraViewProjection,
        const std::function<ID3D12PipelineState*(size_t)>& stateFor, unsigned cull, const std::function<void()>& betweenPhases,
        const std::vector<const Mesh*>* meshes)
    {
        using namespace DirectX;
        ID3D12GraphicsCommandList* const list = f.list;
        const auto& frameObjects = f.frameObjects;
        auto& frameWorlds = f.frameWorlds;
        const auto materialMaps = f.materialMaps;
        auto& commandCursor = f.commandCursor;
        auto& commandLimit = f.commandLimit;
        using DrawCommand = RasterFrame::DrawCommand;
        const auto resetBindings = [&] { ResetBindings(f); };
        const auto visible = [&](const SceneObject& object, size_t objectIndex, CXMMATRIX objectToClip) { return Visible(f, object, objectIndex, objectToClip); };
        const auto reflectionTable = [&](const SceneObject& object) { return ReflectionTable(f, object); };
        const auto objectConstants = [&](const SceneObject& object, size_t objectIndex, const XMMATRIX& objectWorld, const XMMATRIX& objectToClip) { return ObjectConstants(f, object, objectIndex, objectWorld, objectToClip); };
        const auto screenBox = [&](const XMFLOAT3& low, const XMFLOAT3& high, CXMMATRIX toClip, bool keep, UINT width, UINT height, XMFLOAT4* out) { ScreenBox(low, high, toClip, keep, width, height, out); };
    // GPU-driven camera passes: worker threads test visibility, write constants and draw arguments;
    // the GPU then reads the arguments with one ExecuteIndirect per pipeline / reflection table instead
    // of ~6 API calls per object. The argument buffer holds four camera passes of every object's draws
    // (clusters drawn separately at most).
    // stateFor(objectIndex) returns the object's pipeline, or null to leave it out of the pass.
    // Returns false when indirect drawing is off (the caller records per-draw calls).
    // cull (GPU occlusion cull, D3D12OcclusionCull): CullOpaque tests the commands against the finished depth
    // prepass (tiles built by the caller); CullPrepass draws the prepass in two phases, objects the opaque pass saw
    // last frame first, then betweenPhases() (depth tiles of what is drawn), then the others that pass the test.
    // CullShadow tests against the tiles of a shadow map slice (m_ShadowSize texels square), without a record.
    // meshes (optional): the mesh to draw per object instead of object.mesh (shadow LODs), filled by stateFor.
        if (!m_DrawSignature) return false;
        const bool gpuCull = cull != CullNone && m_OcclusionCull;
        const UINT boxWidth = cull == CullShadow ? m_ShadowSize : m_Width, boxHeight = cull == CullShadow ? m_ShadowSize : m_Height;
        struct Batch { ID3D12PipelineState* state; UINT64 reflection; std::vector<DrawCommand> commands; std::vector<XMFLOAT4> bounds; };
        constexpr size_t chunk = 256;
        const size_t objectCount = frameObjects.size();
        std::vector<std::vector<Batch>> chunkBatches((objectCount + chunk - 1) / chunk);
        std::vector<UINT> drawn(chunkBatches.size()), culled(chunkBatches.size());
        ParallelChunks(objectCount, chunk, [&](size_t begin, size_t end, size_t id)
        {
            auto& batches = chunkBatches[id];
            for (size_t i = begin; i < end; ++i)
            {
                ID3D12PipelineState* state = stateFor(i);
                if (!state) continue;
                const auto& object = frameObjects[i];
                if (!object.mesh)
                    throw std::invalid_argument("Scene object requires a mesh.");
                const Mesh* mesh = meshes && (*meshes)[i] ? (*meshes)[i] : object.mesh.get();
                const auto objectWorld = XMLoadFloat4x4(&frameWorlds[i]);
                const auto objectToClip = objectWorld*cameraViewProjection;
                if (!visible(object, i, objectToClip)) { ++culled[id]; continue; }
                ++drawn[id];
                DrawCommand command{};
                command.constants = objectConstants(object, i, objectWorld, objectToClip);
                // Particle clouds draw through the per-frame stream above (none = nothing to draw).
                if (object.particles && m_ClothViews[i].SizeInBytes == 0) continue;
                const UINT64 reflection = reflectionTable(object).ptr;
                Batch* batch = nullptr;
                for (auto& candidate : batches)
                    if (candidate.state == state && candidate.reflection == reflection) { batch = &candidate; break; }
                if (!batch) { batches.push_back({state, reflection, {}}); batch = &batches.back(); }
                const bool clothDraw = m_ClothViews[i].SizeInBytes != 0;
                command.vertices[0] = mesh->GetVertexView();
                command.vertices[1] = clothDraw ? m_ClothPreviousViews[i] : mesh->GetMorphView();
                command.vertices[2] = clothDraw ? m_ClothViews[i] : mesh->GetVertexView();
                command.indices = clothDraw && m_ClothIndexViews[i].SizeInBytes ? m_ClothIndexViews[i] : mesh->GetIndexView();
                command.draw.InstanceCount = 1;
                const auto& clusters = mesh->GetClusters();
                const float windStrength = m_WindEnabled ? object.material.windStrength : 0.0f;
                // Meshes whose drawn shape leaves their bind-pose box are never occlusion culled.
                const bool keep = object.skeleton || clothDraw || object.particles || windStrength > 0
                    || mesh->GetMorphView().StrideInBytes != 0;
                const auto push = [&](const XMFLOAT3& low, const XMFLOAT3& high)
                {
                    batch->commands.push_back(command);
                    if (!gpuCull) return;
                    XMFLOAT4 box[2];
                    screenBox(low, high, objectToClip, keep, boxWidth, boxHeight, box);
                    const UINT objectIndex = static_cast<UINT>(i); // the cull's per-object visibility record
                    std::memcpy(&box[1].z, &objectIndex, sizeof(objectIndex));
                    batch->bounds.insert(batch->bounds.end(), box, box + 2);
                };
                if (clusters.empty() || object.skeleton || clothDraw || !m_FrustumCulling)
                {
                    command.draw.IndexCountPerInstance = mesh->GetIndexCount();
                    push(mesh->GetMinimum(), mesh->GetMaximum());
                    continue;
                }
                // Large static meshes: only the visible clusters, consecutive ones merged.
                UINT first = 0, count = 0;
                XMFLOAT3 low{}, high{};
                const auto emit = [&]
                {
                    if (!count) return;
                    command.draw.StartIndexLocation = first;
                    command.draw.IndexCountPerInstance = count;
                    push(low, high);
                };
                for (const auto& cluster : clusters)
                {
                    if (!mesh->IsClusterVisible(cluster, objectToClip, windStrength)) continue;
                    if (count && first + count == cluster.firstIndex)
                    {
                        count += cluster.indexCount;
                        low = {std::min(low.x, cluster.minimum.x), std::min(low.y, cluster.minimum.y), std::min(low.z, cluster.minimum.z)};
                        high = {std::max(high.x, cluster.maximum.x), std::max(high.y, cluster.maximum.y), std::max(high.z, cluster.maximum.z)};
                        continue;
                    }
                    emit();
                    first = cluster.firstIndex; count = cluster.indexCount; low = cluster.minimum; high = cluster.maximum;
                }
                emit();
            }
        });
        std::vector<Batch> merged;
        for (auto& batches : chunkBatches)
            for (auto& batch : batches)
            {
                auto found = std::find_if(merged.begin(), merged.end(), [&](const Batch& b)
                    { return b.state == batch.state && b.reflection == batch.reflection; });
                if (found == merged.end()) merged.push_back(std::move(batch));
                else
                {
                    found->commands.insert(found->commands.end(), batch.commands.begin(), batch.commands.end());
                    found->bounds.insert(found->bounds.end(), batch.bounds.begin(), batch.bounds.end());
                }
            }
        for (size_t id = 0; id < drawn.size(); ++id) { m_DrawCount += drawn[id]; m_CulledCount += culled[id]; }
        // Upload every batch; with the cull, its compute pass compacts each batch into the same range of the
        // cull's argument buffer and counts it in slot = batch number.
        const UINT64 boundsBase = m_DrawCommandCapacity / (sizeof(DrawCommand) + 32) * sizeof(DrawCommand);
        std::vector<UINT64> cursors(merged.size());
        std::vector<bool> culledBatch(merged.size());
        unsigned cullSlot = 0;
        using CullMode = D3D12OcclusionCull::Mode;
        if (gpuCull && cull == CullPrepass) m_OcclusionCull->BeginFrame(list);
        for (size_t b = 0; b < merged.size(); ++b)
        {
            const auto& batch = merged[b];
            if (batch.commands.empty()) continue;
            if (commandCursor + batch.commands.size() > commandLimit)
                throw std::logic_error("Indirect draw buffer overflow.");
            std::memcpy(m_DrawCommandData + commandCursor*sizeof(DrawCommand), batch.commands.data(), batch.commands.size()*sizeof(DrawCommand));
            cursors[b] = commandCursor;
            if (gpuCull && cullSlot < D3D12OcclusionCull::MaxBatches)
            {
                std::memcpy(m_DrawCommandData + boundsBase + commandCursor*32, batch.bounds.data(), batch.bounds.size()*sizeof(XMFLOAT4));
                m_OcclusionCull->Cull(list, m_DrawCommands->GetGPUVirtualAddress(), m_DrawCommands->GetGPUVirtualAddress() + boundsBase,
                    commandCursor, static_cast<UINT>(batch.commands.size()), cullSlot++,
                    cull == CullPrepass ? CullMode::Previous : cull == CullShadow ? CullMode::Shadow : CullMode::Test);
                culledBatch[b] = true;
            }
            commandCursor += batch.commands.size();
        }
        if (gpuCull) m_OcclusionCull->Finish(list);
        list->SetGraphicsRootDescriptorTable(2, materialMaps);
        // phase 0: every batch (culled ones through the counts); phase 1 (prepass): the culled batches' rest.
        for (unsigned phase = 0; phase < (gpuCull && cull == CullPrepass && cullSlot ? 2u : 1u); ++phase)
        {
            if (phase)
            {
                betweenPhases();
                cullSlot = 0;
                for (size_t b = 0; b < merged.size(); ++b)
                    if (culledBatch[b])
                        m_OcclusionCull->Cull(list, m_DrawCommands->GetGPUVirtualAddress(), m_DrawCommands->GetGPUVirtualAddress() + boundsBase,
                            cursors[b], static_cast<UINT>(merged[b].commands.size()), cullSlot++, CullMode::Rest);
                m_OcclusionCull->Finish(list);
                list->SetGraphicsRootDescriptorTable(2, materialMaps);
            }
            cullSlot = 0;
            for (size_t b = 0; b < merged.size(); ++b)
            {
                const auto& batch = merged[b];
                if (batch.commands.empty() || (phase && !culledBatch[b])) continue;
                list->SetPipelineState(batch.state);
                list->SetGraphicsRootDescriptorTable(3, D3D12_GPU_DESCRIPTOR_HANDLE{batch.reflection});
                if (culledBatch[b])
                    list->ExecuteIndirect(m_DrawSignature.Get(), static_cast<UINT>(batch.commands.size()),
                        m_OcclusionCull->Commands(), cursors[b]*sizeof(DrawCommand), m_OcclusionCull->Counts(), UINT64(cullSlot++)*4);
                else
                    list->ExecuteIndirect(m_DrawSignature.Get(), static_cast<UINT>(batch.commands.size()),
                        m_DrawCommands.Get(), cursors[b]*sizeof(DrawCommand), nullptr, 0);
            }
        }
        // Indirect commands leave the constants, vertex and index bindings undefined.
        resetBindings();
        return true;
    }

    void D3D12Pipeline::CopySceneDepth(RasterFrame& f)
    {
        using namespace DirectX;
        ID3D12GraphicsCommandList* const list = f.list;
        bool& reuseDepth = f.reuseDepth;
        const auto transition = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) { Transition(f.list, resource, before, after); };
        // Read-only opaque/SSR/glass passes leave prepass depth unchanged.
        if(reuseDepth) return;
        transition(m_Depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(m_SceneDepth.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(m_SceneDepth.Get(),m_Depth.Get());
        transition(m_Depth.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
        transition(m_SceneDepth.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
}
