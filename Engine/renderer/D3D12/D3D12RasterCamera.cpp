// Raster camera passes: motion, depth prepass + SSAO, sky, opaque, outlines, SSR, glass, blend.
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
    void D3D12Pipeline::RecordCameraPasses(RasterFrame& f)
    {
        using namespace DirectX;
        ID3D12GraphicsCommandList* const list = f.list;
        const Scene& scene = f.scene;
        const XMFLOAT3& cameraPosition = f.cameraPosition;
        const auto& frameObjects = f.frameObjects;
        XMFLOAT4X4& viewProjection = f.viewProjection;
        const D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = f.hdrRtv;
        bool& cameraPass = f.cameraPass;
        auto& boundState = f.boundState;
        auto& localShadowHandle = f.localShadowHandle;
        auto& aoHandle = f.aoHandle;
        auto& viewport = f.viewport;
        auto& scissor = f.scissor;
        bool& reuseDepth = f.reuseDepth;
        const auto cpuMark = [&](size_t stage) { CpuMark(f, stage); };
        const auto mark = [&](UINT index) { Mark(f, index); };
        const auto transition = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) { Transition(f.list, resource, before, after); };
        const auto resetBindings = [&] { ResetBindings(f); };
        const auto drawObject = [&](const SceneObject& object, CXMMATRIX cameraViewProjection, ID3D12PipelineState* state = nullptr, D3D12_GPU_DESCRIPTOR_HANDLE materialTable = {}) { DrawObject(f, object, cameraViewProjection, state, materialTable); };
        const auto drawIndirect = [&](CXMMATRIX cameraViewProjection, const std::function<ID3D12PipelineState*(size_t)>& stateFor, unsigned cull = CullNone, const std::function<void()>& betweenPhases = {}, const std::vector<const Mesh*>* meshes = nullptr) { return DrawIndirect(f, cameraViewProjection, stateFor, cull, betweenPhases, meshes); };
        const auto copySceneDepth = [&] { CopySceneDepth(f); };
        viewport = D3D12_VIEWPORT{ 0, 0, static_cast<float>(m_Width), static_cast<float>(m_Height), 0, 1 };
        scissor = D3D12_RECT{ 0, 0, static_cast<LONG>(m_Width), static_cast<LONG>(m_Height) };
        mark(2);
        cpuMark(2);
        cameraPass = true;
        const auto dsv = m_DsvHeap->GetCPUDescriptorHandleForHeapStart();
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
        const bool motionVectors = m_TaaEnabled || m_MotionDebug;
        const bool geometryPrepass = m_SsaoEnabled || m_SsaoDebug || m_SsrEnabled;
        // With a geometry prepass the motion vectors are written by it (one geometry pass instead of two).
        const bool mergedMotion = motionVectors && geometryPrepass;
        const auto motionRtv = m_TaaRtvHeap->GetCPUDescriptorHandleForHeapStart();
        const float motionClear[4] = {0, 0, -1, 0};
        if (motionVectors && !mergedMotion)
        {
            transition(m_Motion.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
            list->ClearRenderTargetView(motionRtv, motionClear, 0, nullptr);
            list->OMSetRenderTargets(1, &motionRtv, FALSE, &dsv);
            auto motionMaterial = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            motionMaterial.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
            resetBindings();
            if (!drawIndirect(XMLoadFloat4x4(&viewProjection), [&](size_t i) -> ID3D12PipelineState*
                { return frameObjects[i].material.doubleSided ? m_MotionDoubleSidedState.Get() : m_MotionState.Get(); }))
            for (const auto& object : frameObjects)
            {
                drawObject(object, XMLoadFloat4x4(&viewProjection), object.material.doubleSided ? m_MotionDoubleSidedState.Get() : m_MotionState.Get(), motionMaterial);
                motionMaterial.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * MaterialDescriptors;
            }
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            transition(m_Motion.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
        }
        struct SkyConstants
        {
            XMFLOAT4X4 inverseViewProjection;
            XMFLOAT4 cameraPosition;
        } skyConstants;
        XMStoreFloat4x4(&skyConstants.inverseViewProjection, XMMatrixInverse(nullptr, XMLoadFloat4x4(&viewProjection)));
        skyConstants.cameraPosition = { cameraPosition.x, cameraPosition.y, cameraPosition.z, m_NightStars };
        list->SetGraphicsRoot32BitConstants(4, 20, &skyConstants, 0);
        aoHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        aoHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize)*(8+frameObjects.size()*MaterialDescriptors);
        list->SetGraphicsRootDescriptorTable(9,aoHandle);
        auto aoDepthHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        aoDepthHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize)*4;
        list->SetGraphicsRootDescriptorTable(5,aoDepthHandle);
        reuseDepth=m_DepthPrepassReuse && (m_SsaoEnabled || m_SsaoDebug || m_SsrEnabled);
        bool opaqueCull = false;
        if (m_SsaoEnabled || m_SsaoDebug || m_SsrEnabled || m_GiFrame)
        {
            transition(m_AoGeometry.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            auto aoRtv = m_AoRtv->GetCPUDescriptorHandleForHeapStart();
            const float zero[4] = {};
            list->ClearRenderTargetView(aoRtv,zero,0,nullptr);
            const D3D12_CPU_DESCRIPTOR_HANDLE prepassTargets[] = {aoRtv, motionRtv};
            if (mergedMotion)
            {
                transition(m_Motion.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                list->ClearRenderTargetView(motionRtv, motionClear, 0, nullptr);
            }
            list->OMSetRenderTargets(mergedMotion ? 2 : 1, prepassTargets, FALSE, &dsv);
            const bool gpuOcclusion = m_OcclusionCull && m_OcclusionCulling && !m_ProbeCapture;
            // Copies the depth to sceneDepth and, with the GPU cull, builds its depth tiles.
            const auto depthTiles = [&]
            {
                transition(m_Depth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(m_SceneDepth.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
                list->CopyResource(m_SceneDepth.Get(), m_Depth.Get());
                transition(m_Depth.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
                if (!gpuOcclusion)
                {
                    transition(m_SceneDepth.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                    return;
                }
                transition(m_SceneDepth.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                auto sceneDepthSrv = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
                sceneDepthSrv.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 5;
                m_OcclusionCull->BuildTiles(list, sceneDepthSrv, m_Width, m_Height);
                transition(m_SceneDepth.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            };
            auto materialHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            materialHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
            resetBindings();
            const auto prepassState = [&](const auto& material) -> ID3D12PipelineState*
            {
                if (material.Transparent()) return nullptr;
                return m_Prepass[material.alphaMasked ? 1 : 0][mergedMotion ? 1 : 0][material.doubleSided ? 1 : 0].Get();
            };
            if (!drawIndirect(XMLoadFloat4x4(&viewProjection), [&](size_t i) { return prepassState(frameObjects[i].material); },
                gpuOcclusion ? CullPrepass : CullNone, [&]
                {
                    // Depth tiles of the phase-1 draws (the bindings come back for phase 2).
                    list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
                    depthTiles();
                    list->OMSetRenderTargets(mergedMotion ? 2 : 1, prepassTargets, FALSE, &dsv);
                }))
            for (const auto& object : frameObjects)
            {
                if (auto* state = prepassState(object.material))
                    drawObject(object, XMLoadFloat4x4(&viewProjection), state, materialHandle);
                materialHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * MaterialDescriptors;
            }
            if (mergedMotion)
            {
                // Glass in front of opaque surfaces still owns the motion there (transparent history).
                list->OMSetRenderTargets(1, &motionRtv, FALSE, &dsv);
                materialHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
                materialHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
                for (const auto& object : frameObjects)
                {
                    if (object.material.Transparent())
                        drawObject(object, XMLoadFloat4x4(&viewProjection), object.material.doubleSided ? m_MotionGlassDoubleSidedState.Get() : m_MotionGlassState.Get(), materialHandle);
                    materialHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * MaterialDescriptors;
                }
                list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
                transition(m_Motion.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            }
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            mark(3);
            // The prepass depth is the opaque pass's final depth: opaque draws behind it are culled on the GPU.
            depthTiles();
            opaqueCull = gpuOcclusion;
            transition(m_AoGeometry.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            const D3D12_VIEWPORT aoViewport{0,0,static_cast<float>((m_Width+1)/2),static_cast<float>((m_Height+1)/2),0,1};
            const D3D12_RECT aoScissor{0,0,static_cast<LONG>((m_Width+1)/2),static_cast<LONG>((m_Height+1)/2)};
            list->RSSetViewports(1,&aoViewport); list->RSSetScissorRects(1,&aoScissor);
            for (UINT pass=0;pass<((m_SsaoEnabled || m_SsaoDebug) ? 2u : 0u);++pass)
            {
                aoRtv.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
                transition(m_Ao[pass].Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
                list->OMSetRenderTargets(1,&aoRtv,FALSE,nullptr);
                list->SetPipelineState(pass == 0 ? m_AoState.Get() : m_AoBlurState.Get());
                list->DrawInstanced(3,1,0,0);
                list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
                transition(m_Ao[pass].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            }
            if (m_GiFrame) RecordHybridGi(list); // ray traced GI at the AO resolution, before the opaque pass reads it
            if(!reuseDepth) list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
            list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        }
        else mark(3); // timestamp 3 closes "Prepass" (geometry) and opens "SSAO" (the AO kernel)
        mark(4);
        auto depthHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        depthHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 4;
        list->SetGraphicsRootDescriptorTable(5, depthHandle);
        list->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);
        ID3D12DescriptorHeap* heaps[] = { m_ShadowSrvHeap.Get() };
        list->SetDescriptorHeaps(1, heaps);{auto bakedHandle=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*m_BakedDescriptor;list->SetGraphicsRootDescriptorTable(10,bakedHandle);bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*3;list->SetGraphicsRootDescriptorTable(11,bakedHandle);list->SetGraphicsRootConstantBufferView(12,m_DecalConstants[m_ActiveFrame]->GetGPUVirtualAddress());BindProbeGrid(list);}
        list->SetGraphicsRootDescriptorTable(1, m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart());
        BindHybridGi(list);
        auto environmentHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        environmentHandle.ptr += m_SrvDescriptorSize;
        list->SetGraphicsRootDescriptorTable(3, environmentHandle);
        list->SetPipelineState(m_SkyState.Get());
        list->DrawInstanced(3, 1, 0, 0);
        // Opaque pipelines declare the SSR input targets 1..3: the real ones with SSR (weight cleared = no reflection
        // where nothing opaque is drawn), null views without.
        {
            const UINT rtvStride = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            auto reflectionRtv = m_ReflectionRtv->GetCPUDescriptorHandleForHeapStart();
            if (!m_SsrEnabled) reflectionRtv.ptr += 3 * static_cast<SIZE_T>(rtvStride);
            D3D12_CPU_DESCRIPTOR_HANDLE targets[4] = {hdrRtv};
            for (UINT i = 0; i < 3; ++i) { targets[1+i] = reflectionRtv; reflectionRtv.ptr += rtvStride; }
            if (m_SsrEnabled)
            {
                for (auto& target : m_Reflection) transition(target.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                const float zero[4] = {};
                list->ClearRenderTargetView(targets[2], zero, 0, nullptr);
            }
            list->OMSetRenderTargets(4, targets, FALSE, &dsv);
        }
        list->SetPipelineState(m_State.Get());
        auto albedoHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        albedoHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
        std::vector<std::size_t> glassObjects, blendObjects;
        const auto& objects = frameObjects;
        const bool fastSurface = m_SunIntensity == 0 && !m_SsaoEnabled && !m_SsrEnabled
            && !m_LocalVolumetricEnabled && !m_CascadeDebug && m_SsaoSamples < 32;
        resetBindings(); boundState = m_State.Get();
        const bool decalSurfaces = !scene.GetProjectedDecals().empty();
        if (decalSurfaces) EnsureDecalStates();
        for (std::size_t i = 0; i < objects.size(); ++i)
        {
            const auto& object = objects[i];
            if (object.material.glass) glassObjects.push_back(i); else if (object.material.alphaBlend) blendObjects.push_back(i);
        }
        const auto opaqueState = [&](std::size_t i) -> ID3D12PipelineState*
        {
            const auto& material = objects[i].material;
            if (material.glass || material.alphaBlend) return nullptr;
            return decalSurfaces
                ? (reuseDepth
                    ? (material.doubleSided ? m_DecalDepthReuseDoubleSidedState.Get() : m_DecalDepthReuseState.Get())
                    : fastSurface
                    ? (material.doubleSided ? m_DecalFastDoubleSidedState.Get() : m_DecalFastState.Get())
                    : (material.doubleSided ? m_DecalDoubleSidedState.Get() : m_DecalState.Get()))
                : reuseDepth
                ? (material.doubleSided ? m_DepthReuseDoubleSidedState.Get() : m_DepthReuseState.Get())
                : fastSurface
                ? (material.doubleSided ? m_FastDoubleSidedState.Get() : m_FastState.Get())
                : (material.doubleSided ? m_DoubleSidedState.Get() : m_State.Get());
        };
        if (!drawIndirect(XMLoadFloat4x4(&viewProjection), opaqueState, opaqueCull ? CullOpaque : CullNone))
            for (std::size_t i = 0; i < objects.size(); ++i)
            {
                if (auto* state = opaqueState(i)) drawObject(objects[i], XMLoadFloat4x4(&viewProjection), state, albedoHandle);
                albedoHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * MaterialDescriptors;
            }
        // Toon outlines (inverted hull) for opaque toon materials with an outline width.
        if (m_OutlineState)
        {
            auto outlineHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            outlineHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
            for (std::size_t i = 0; i < objects.size(); ++i, outlineHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * MaterialDescriptors)
            {
                const auto& material = objects[i].material;
                if (material.characterType == 4 && material.outline > 0 && !material.glass && !material.alphaBlend && !objects[i].particles)
                    drawObject(objects[i], XMLoadFloat4x4(&viewProjection), m_OutlineState.Get(), outlineHandle);
            }
        }
        mark(5);
        list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
        if (m_SsrEnabled)
        {
            // One full-screen pass over the opaque pass's SSR inputs (it replaced a second draw of every opaque object).
            for (auto& target : m_Reflection) transition(target.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(m_SceneColor.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyResource(m_SceneColor.Get(), m_HdrColor.Get());
            transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(m_SceneColor.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            copySceneDepth();
            list->OMSetRenderTargets(1, &hdrRtv, FALSE, nullptr);
            auto sceneHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            sceneHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 4;
            list->SetGraphicsRootDescriptorTable(5, sceneHandle);
            auto reflectionHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            reflectionHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * m_ReflectionDescriptor;
            list->SetGraphicsRootDescriptorTable(13, reflectionHandle); BindHybridGeometry(list); // RT reflection hit shading
            list->SetPipelineState(m_SsrComposeState.Get());
            list->DrawInstanced(3, 1, 0, 0);
            resetBindings();
        }
        list->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);
        mark(6);
        if (!glassObjects.empty() && !m_OitEnabled)
        {
            const auto distanceSquared = [&](std::size_t index)
            {
                const auto& p = objects[index].transform.position;
                const float x = p.x - cameraPosition.x, y = p.y - cameraPosition.y, z = p.z - cameraPosition.z;
                return x*x + y*y + z*z;
            };
            std::stable_sort(glassObjects.begin(), glassObjects.end(), [&](std::size_t a, std::size_t b)
                { return distanceSquared(a) > distanceSquared(b); });
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            copySceneDepth();
            for (auto index : glassObjects)
            {
                list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
                transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(m_SceneColor.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
                list->CopyResource(m_SceneColor.Get(), m_HdrColor.Get());
                transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                transition(m_SceneColor.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                list->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);
                auto sceneHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
                sceneHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 4;
                list->SetGraphicsRootDescriptorTable(5, sceneHandle);
                auto materialHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
                materialHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * (6 + index * MaterialDescriptors);
                resetBindings();
                drawObject(objects[index], XMLoadFloat4x4(&viewProjection), m_GlassState.Get(), materialHandle);
            }
        }
        if (!glassObjects.empty() && m_OitEnabled)
        {
            EnsureOitTargets();
            list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
            copySceneDepth();
            transition(m_HdrColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(m_SceneColor.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyResource(m_SceneColor.Get(),m_HdrColor.Get());
            transition(m_HdrColor.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(m_SceneColor.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transition(m_OitAccumulation.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(m_OitRevealage.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            auto a=m_OitRtv->GetCPUDescriptorHandleForHeapStart(),r=a;
            r.ptr+=m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            const float zero[4]={},one[4]={1,1,1,1};
            list->ClearRenderTargetView(a,zero,0,nullptr); list->ClearRenderTargetView(r,one,0,nullptr);
            D3D12_CPU_DESCRIPTOR_HANDLE targets[]={a,r}; list->OMSetRenderTargets(2,targets,FALSE,&dsv);
            auto sceneHandle=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart(); sceneHandle.ptr+=m_SrvDescriptorSize*4;
            list->SetGraphicsRootDescriptorTable(5,sceneHandle);
            for (auto index:glassObjects)
            {
                auto material=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart(); material.ptr+=m_SrvDescriptorSize*(6+index*MaterialDescriptors);
                resetBindings();
                drawObject(objects[index],XMLoadFloat4x4(&viewProjection),objects[index].material.doubleSided?m_OitDoubleSidedState.Get():m_OitState.Get(),material);
            }
            list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
            transition(m_OitAccumulation.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transition(m_OitRevealage.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            ID3D12DescriptorHeap* oitHeaps[]={m_OitSrv.Get()}; list->SetDescriptorHeaps(1,oitHeaps);
            list->SetGraphicsRootSignature(m_PostRootSignature.Get()); list->SetPipelineState(m_OitComposeState.Get());
            auto srv=m_OitSrv->GetGPUDescriptorHandleForHeapStart(); list->SetGraphicsRootDescriptorTable(0,srv);
            srv.ptr+=m_SrvDescriptorSize; list->SetGraphicsRootDescriptorTable(2,srv);
            srv.ptr+=m_SrvDescriptorSize; list->SetGraphicsRootDescriptorTable(3,srv);
            list->OMSetRenderTargets(1,&hdrRtv,FALSE,nullptr); list->DrawInstanced(3,1,0,0);
            list->SetDescriptorHeaps(1,heaps); list->SetGraphicsRootSignature(m_RootSignature.Get()); BindHybrid(list);{auto bakedHandle=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*m_BakedDescriptor;list->SetGraphicsRootDescriptorTable(10,bakedHandle);bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*3;list->SetGraphicsRootDescriptorTable(11,bakedHandle);list->SetGraphicsRootConstantBufferView(12,m_DecalConstants[m_ActiveFrame]->GetGPUVirtualAddress());BindProbeGrid(list);}
            list->SetGraphicsRootConstantBufferView(6,m_LightConstants->GetGPUVirtualAddress());
            list->SetGraphicsRootDescriptorTable(1,m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart());
            list->SetGraphicsRootDescriptorTable(3,environmentHandle);
            list->SetGraphicsRootDescriptorTable(5,sceneHandle);
            list->SetGraphicsRootDescriptorTable(7,localShadowHandle);
            list->SetGraphicsRootDescriptorTable(9,aoHandle);
            list->SetGraphicsRoot32BitConstants(4,20,&skyConstants,0);
        }
        if (!blendObjects.empty())
        {
            // Alpha-blended surfaces (glTF BLEND): lit like opaque ones, composited back to front over the
            // finished opaque / glass image, depth tested but not written.
            const auto distanceSquared = [&](std::size_t index)
            {
                const auto& p = objects[index].transform.position;
                const float x = p.x - cameraPosition.x, y = p.y - cameraPosition.y, z = p.z - cameraPosition.z;
                return x*x + y*y + z*z;
            };
            std::stable_sort(blendObjects.begin(), blendObjects.end(), [&](std::size_t a, std::size_t b) { return distanceSquared(a) > distanceSquared(b); });
            EnsureBlendStates();
            list->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);
            resetBindings();
            for (auto index : blendObjects)
            {
                auto material = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
                material.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * (6 + index * MaterialDescriptors);
                drawObject(objects[index], XMLoadFloat4x4(&viewProjection), objects[index].material.doubleSided ? m_BlendDoubleSidedState.Get() : m_BlendState.Get(), material);
            }
        }
        mark(7);
        cpuMark(3);
    }
}
