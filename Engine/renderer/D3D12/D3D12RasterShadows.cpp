// Raster shadow maps: sun cascades, rain cover map, local light slices.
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
    void D3D12Pipeline::RecordShadows(RasterFrame& f)
    {
        using namespace DirectX;
        ID3D12GraphicsCommandList* const list = f.list;
        const Scene& scene = f.scene;
        const auto& frameObjects = f.frameObjects;
        auto& cascades = f.cascades;
        auto& frameWorlds = f.frameWorlds;
        auto& lightConstants = f.lightConstants;
        UINT& nextShadowSlice = f.nextShadowSlice;
        auto& localShadowHandle = f.localShadowHandle;
        const auto cpuMark = [&](size_t stage) { CpuMark(f, stage); };
        const auto mark = [&](UINT index) { Mark(f, index); };
        const auto transition = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) { Transition(f.list, resource, before, after); };
        const auto resetBindings = [&] { ResetBindings(f); };
        const auto drawObject = [&](const SceneObject& object, CXMMATRIX cameraViewProjection, ID3D12PipelineState* state = nullptr, D3D12_GPU_DESCRIPTOR_HANDLE materialTable = {}) { DrawObject(f, object, cameraViewProjection, state, materialTable); };
        const auto drawIndirect = [&](CXMMATRIX cameraViewProjection, const std::function<ID3D12PipelineState*(size_t)>& stateFor, unsigned cull = CullNone, const std::function<void()>& betweenPhases = {}, const std::vector<const Mesh*>* meshes = nullptr) { return DrawIndirect(f, cameraViewProjection, stateFor, cull, betweenPhases, meshes); };
        list->SetGraphicsRootSignature(m_RootSignature.Get());
        list->SetGraphicsRootConstantBufferView(6, m_LightConstants->GetGPUVirtualAddress());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = m_ShadowMap.Get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        list->ResourceBarrier(1, &barrier);
        const D3D12_VIEWPORT shadowViewport{ 0, 0, static_cast<float>(ShadowSize), static_cast<float>(ShadowSize), 0, 1 };
        const D3D12_RECT shadowScissor{ 0, 0, ShadowSize, ShadowSize };
        auto shadowDsv = m_ShadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
        list->RSSetViewports(1, &shadowViewport);
        list->RSSetScissorRects(1, &shadowScissor);
        ID3D12DescriptorHeap* shadowHeaps[] = { m_ShadowSrvHeap.Get() };
        list->SetDescriptorHeaps(1, shadowHeaps);{auto bakedHandle=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*m_BakedDescriptor;list->SetGraphicsRootDescriptorTable(10,bakedHandle);bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*3;list->SetGraphicsRootDescriptorTable(11,bakedHandle);list->SetGraphicsRootConstantBufferView(12,m_DecalConstants[m_ActiveFrame]->GetGPUVirtualAddress());}
        // Shadow casters: everything that changes a shadow depth map (meshes, transforms, alpha masks,
        // wind, skinned poses). Cascades and local shadow slices are re-rendered only when it or their
        // matrix changed.
        std::uint64_t casterSignature = 14695981039346656037ull;
        // Eight bytes per step (byte-wise FNV cost ~1 ms a frame on 9000 casters).
        const auto hashBytes = [&](const void* data, size_t size)
        {
            const auto* bytes=static_cast<const unsigned char*>(data);
            size_t i=0;
            for (;i+8<=size;i+=8) { std::uint64_t word; std::memcpy(&word,bytes+i,8); casterSignature=(casterSignature^word)*1099511628211ull; casterSignature^=casterSignature>>29; }
            for (;i<size;++i) { casterSignature^=bytes[i]; casterSignature*=1099511628211ull; }
        };
        const auto hashCaster = [&](const auto& value) { hashBytes(&value, sizeof(value)); };
        hashCaster(reinterpret_cast<std::uintptr_t>(&scene));
        for (size_t i=0;i<frameObjects.size();++i)
        {
            const auto& object=frameObjects[i];
            if (!object.castsShadow || object.hidden || object.material.glass) continue;
            const auto& material=object.material;
            hashCaster(i);
            hashCaster(reinterpret_cast<std::uintptr_t>(object.mesh.get()));
            hashCaster(frameWorlds[i]);
            hashCaster(material.doubleSided); hashCaster(material.AlphaTested());
            if (material.AlphaTested())
            {
                hashCaster(reinterpret_cast<std::uintptr_t>(material.albedoTexture.get()));
                hashCaster(material.baseColor.w); hashCaster(material.alphaCutoff); hashCaster(material.uvScale);
            }
            const float wind=m_WindEnabled ? material.windStrength : 0;
            hashCaster(wind);
            if (wind>0) { hashCaster(material.windPhase); hashCaster(m_WindTime); }
            if (object.cloth) hashCaster(object.cloth->revision);
            if (object.particles) hashCaster(object.particles->revision);
            if (object.skeleton)
            {
                hashBytes(object.skeleton->matrices.data(), object.skeleton->matrices.size()*sizeof(object.skeleton->matrices[0]));
                for (const auto& [name,weight] : object.skeleton->morphs) hashCaster(weight);
                for (const auto& [node,weights] : object.skeleton->animatedMorphs) hashBytes(weights.data(), sizeof(weights));
            }
        }
        const auto shadowState = [&](const SceneObject& object)
        {
            const auto& material = object.material;
            if (material.AlphaTested()) return material.doubleSided ? m_DoubleSidedShadowState.Get() : m_ShadowState.Get();
            return material.doubleSided ? m_ShadowOpaqueDoubleSidedState.Get() : m_ShadowOpaqueState.Get();
        };
        // One shadow depth map: GPU-driven like the camera passes (worker threads cull and write the draws). Orthographic
        // maps (cascades, rain cover) skip casters smaller than a texel there and draw the others with the automatic LOD
        // that fits the map's texels. With the GPU occlusion cull they draw in two phases: the large casters (floors,
        // roofs, walls), then the tiles of that depth, then the rest tested against it on the GPU (a caster hidden behind
        // depth already written adds nothing to the map, so the map is unchanged). Skinned, cloth and particle casters
        // are drawn in the first phase without a size test.
        constexpr float ShadowCasterMinimumTexels = 1.0f, ShadowOccluderTexels = 256.0f;
        const auto drawShadowCasters = [&](const XMFLOAT4X4& matrix, bool orthographic, bool rainCover, int slice)
        {
            const auto lightViewProjection = XMLoadFloat4x4(&matrix);
            std::vector<const Mesh*> meshes(frameObjects.size());
            const bool occlusion = orthographic && slice >= 0 && m_OcclusionCulling && m_OcclusionCull && m_DrawSignature;
            unsigned phase = 0; // 0: every caster, 1: large casters, 2: the others
            const auto stateFor = [&](size_t i) -> ID3D12PipelineState*
            {
                const auto& object = frameObjects[i];
                if (object.hidden || object.material.glass || (rainCover ? object.particles != nullptr : !object.castsShadow)) return nullptr;
                if (orthographic && !object.skeleton && !object.cloth && !object.particles)
                {
                    const auto lo = object.mesh->GetMinimum(), hi = object.mesh->GetMaximum();
                    const auto toClip = XMLoadFloat4x4(&frameWorlds[i]) * lightViewProjection;
                    float x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX;
                    for (unsigned corner = 0; corner < 8; ++corner)
                    {
                        XMFLOAT4 p;
                        XMStoreFloat4(&p, XMVector4Transform(XMVectorSet(corner&1 ? hi.x : lo.x, corner&2 ? hi.y : lo.y, corner&4 ? hi.z : lo.z, 1), toClip));
                        x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
                    }
                    const float texels = std::max(x1 - x0, y1 - y0) * .5f * ShadowSize;
                    if (texels < ShadowCasterMinimumTexels) return nullptr;
                    if ((phase == 1 && texels < ShadowOccluderTexels) || (phase == 2 && texels >= ShadowOccluderTexels)) return nullptr;
                    // Shadow LOD: the coarsest automatic LOD whose error stays under the camera bound in texels of this map.
                    if (m_LodEnabled && !m_ProbeCapture)
                        for (const auto& lod : object.lods)
                            if (texels < lod.maximumPixelDiameter) meshes[i] = lod.mesh.get();
                }
                else if (phase == 2) return nullptr;
                return shadowState(object);
            };
            if (occlusion)
            {
                phase = 1;
                drawIndirect(lightViewProjection, stateFor, CullNone, {}, &meshes);
                // Tiles of what phase 1 wrote: this slice readable by compute meanwhile (the others stay depth targets).
                D3D12_RESOURCE_BARRIER read{};
                read.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                read.Transition.pResource = m_ShadowMap.Get();
                read.Transition.Subresource = static_cast<UINT>(slice);
                read.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                read.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                list->ResourceBarrier(1, &read);
                m_OcclusionCull->BuildTiles(list, m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart(), ShadowSize, ShadowSize, slice);
                std::swap(read.Transition.StateBefore, read.Transition.StateAfter);
                list->ResourceBarrier(1, &read);
                phase = 2;
                drawIndirect(lightViewProjection, stateFor, CullShadow, {}, &meshes);
                return;
            }
            if (drawIndirect(lightViewProjection, stateFor, CullNone, {}, &meshes)) return;
            auto materialHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            materialHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
            resetBindings();
            for (size_t i = 0; i < frameObjects.size(); ++i)
                if (auto* state = stateFor(i)) drawObject(frameObjects[i], lightViewProjection, state, materialHandle);
        };
        cpuMark(1);
        const bool sunShadows = m_SunIntensity > 0 || m_CascadeDebug;
        // E999_SHADOW_NO_CACHE (development): re-render every cascade each frame, the cost of a moving camera.
        static const bool shadowNoCache = std::getenv("E999_SHADOW_NO_CACHE") != nullptr;
        for (UINT cascade = 0; cascade < (sunShadows ? 4u : 0u); ++cascade)
        {
            const bool cached = !shadowNoCache && m_CascadeCacheValid[cascade] && m_CascadeSignature[cascade]==casterSignature
                && std::memcmp(&m_CascadeMatrices[cascade], &cascades[cascade], sizeof(XMFLOAT4X4))==0;
            if (!cached)
            {
                list->ClearDepthStencilView(shadowDsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
                list->OMSetRenderTargets(0, nullptr, FALSE, &shadowDsv);
                drawShadowCasters(cascades[cascade], true, false, static_cast<int>(cascade));
                m_CascadeMatrices[cascade] = cascades[cascade];
                m_CascadeSignature[cascade] = casterSignature;
                m_CascadeCacheValid[cascade] = true;
                ++m_CascadeRenders;
            }
            shadowDsv.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        }
        // Rain cover map (slice 4): what the sky sees straight down, for dry ground under roofs. Re-rendered when the
        // casters or the (snapped) camera window change, and only while there is weather.
        if (m_Weather.Active())
        {
            const bool cached = m_RainCacheValid && m_RainSignature==casterSignature && std::memcmp(&m_RainRendered, &m_RainMatrix, sizeof(XMFLOAT4X4))==0;
            if (!cached)
            {
                auto rainDsv = m_ShadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
                rainDsv.ptr += 4 * m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
                list->ClearDepthStencilView(rainDsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
                list->OMSetRenderTargets(0, nullptr, FALSE, &rainDsv);
                drawShadowCasters(m_RainMatrix, true, true, 4);
                m_RainRendered = m_RainMatrix; m_RainSignature = casterSignature; m_RainCacheValid = true;
            }
        }
        else m_RainCacheValid = false;        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        list->ResourceBarrier(1, &barrier);

        mark(1);
        std::uint64_t shadowSignature = casterSignature;
        const auto hashShadowValue = [&](const auto& value)
        {
            const auto* bytes=reinterpret_cast<const unsigned char*>(&value);
            for (size_t i=0;i<sizeof(value);++i) { shadowSignature^=bytes[i]; shadowSignature*=1099511628211ull; }
        };
        hashShadowValue(nextShadowSlice);
        for (UINT slice=0;slice<nextShadowSlice;++slice) hashShadowValue(lightConstants.matrices[slice]);
        const bool updateLocalShadows = !m_LocalShadowCaching || !m_LocalShadowCacheValid || shadowSignature!=m_LocalShadowSignature;
        if (nextShadowSlice > 0 && updateLocalShadows)
        {
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            transition(m_LocalShadowMap.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
            const D3D12_VIEWPORT localViewport{0, 0, static_cast<float>(LocalShadowSize), static_cast<float>(LocalShadowSize), 0, 1};
            const D3D12_RECT localScissor{0, 0, LocalShadowSize, LocalShadowSize};
            list->RSSetViewports(1, &localViewport);
            list->RSSetScissorRects(1, &localScissor);
            auto localDsv = m_LocalShadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
            for (UINT slice = 0; slice < nextShadowSlice; ++slice)
            {
                list->ClearDepthStencilView(localDsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
                list->OMSetRenderTargets(0, nullptr, FALSE, &localDsv);
                drawShadowCasters(lightConstants.matrices[slice], false, false, -1);
                localDsv.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
            }
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            transition(m_LocalShadowMap.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            m_LocalShadowSignature=shadowSignature; m_LocalShadowCacheValid=true;
        }
        if (nextShadowSlice==0) m_LocalShadowCacheValid=false;
        localShadowHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        localShadowHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * (6 + frameObjects.size() * MaterialDescriptors);
        list->SetGraphicsRootDescriptorTable(7, localShadowHandle);
    }
}
