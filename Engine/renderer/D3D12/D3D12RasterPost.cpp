// Raster post: fog, precipitation, fluids, TAA, exposure, bloom, tone map; frame history.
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
    bool D3D12Pipeline::RecordPost(RasterFrame& f)
    {
        using namespace DirectX;
        ID3D12GraphicsCommandList* const list = f.list;
        ID3D12Resource* const backBuffer = f.backBuffer;
        const D3D12_CPU_DESCRIPTOR_HANDLE rtv = f.rtv;
        const auto& frameObjects = f.frameObjects;
        XMFLOAT2& jitterUv = f.jitterUv;
        const bool gpuTiming = f.gpuTiming;
        const D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = f.hdrRtv;
        auto& aoHandle = f.aoHandle;
        auto& viewport = f.viewport;
        auto& scissor = f.scissor;
        const auto cpuMark = [&](size_t stage) { CpuMark(f, stage); };
        const auto mark = [&](UINT index) { Mark(f, index); };
        const auto transition = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) { Transition(f.list, resource, before, after); };
        const auto copySceneDepth = [&] { CopySceneDepth(f); };
        if (m_FogEnabled && m_FogDensity > 0 && !m_CascadeDebug && !m_MotionDebug)
        {
            list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
            if(!m_FogBlending)
            {
                transition(m_HdrColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(m_SceneColor.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
                list->CopyResource(m_SceneColor.Get(),m_HdrColor.Get());
                transition(m_HdrColor.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
                transition(m_SceneColor.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            }
            copySceneDepth();
            list->OMSetRenderTargets(1,&hdrRtv,FALSE,nullptr);
            auto fogHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            fogHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize)*4;
            list->SetGraphicsRootDescriptorTable(5,fogHandle);
            if (m_HalfFog && (m_VolumetricEnabled || m_LocalVolumetricEnabled))
            {
                const UINT fogScale=m_Width>=3200 ? 4 : 2;
                const D3D12_VIEWPORT halfViewport{0,0,static_cast<float>((m_Width+fogScale-1)/fogScale),static_cast<float>((m_Height+fogScale-1)/fogScale),0,1};
                const D3D12_RECT halfScissor{0,0,static_cast<LONG>((m_Width+fogScale-1)/fogScale),static_cast<LONG>((m_Height+fogScale-1)/fogScale)};
                transition(m_HalfFogTexture.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
                auto halfRtv = m_HalfFogRtv->GetCPUDescriptorHandleForHeapStart();
                list->OMSetRenderTargets(1,&halfRtv,FALSE,nullptr);
                list->RSSetViewports(1,&halfViewport);
                list->RSSetScissorRects(1,&halfScissor);
                list->SetPipelineState(m_FogHalfState.Get());
                list->DrawInstanced(3,1,0,0);
                list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
                transition(m_HalfFogTexture.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                auto halfHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
                halfHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize)*(7+frameObjects.size()*MaterialDescriptors);
                list->SetGraphicsRootDescriptorTable(8,halfHandle);
                list->OMSetRenderTargets(1,&hdrRtv,FALSE,nullptr);
                list->RSSetViewports(1,&viewport);
                list->RSSetScissorRects(1,&scissor);
                list->SetPipelineState(m_FogBlending ? m_FogComposeState.Get() : m_FogComposeReferenceState.Get());
            }
            else list->SetPipelineState(m_FogBlending ? m_FogState.Get() : m_FogReferenceState.Get());
            list->DrawInstanced(3,1,0,0);
        }
        // Falling rain / snow over the lit scene (premultiplied, behind scene depth), before TAA and post.
        if ((m_Weather.rain > 0 || m_Weather.snow > 0) && !m_CascadeDebug && !m_MotionDebug && !m_ProbeCapture)
        {
            list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
            copySceneDepth();
            list->OMSetRenderTargets(1,&hdrRtv,FALSE,nullptr);
            auto depthTable = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            depthTable.ptr += static_cast<UINT64>(m_SrvDescriptorSize)*4;
            list->SetGraphicsRootDescriptorTable(5,depthTable);
            list->SetPipelineState(m_PrecipitationState.Get());
            list->DrawInstanced(3,1,0,0);
        }        list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
        if (m_ProbeCapture)
        {
            transition(m_HdrColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(backBuffer,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyResource(backBuffer,m_HdrColor.Get());
            transition(backBuffer,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(m_HdrColor.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            return false;
        }
        transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        // Volumetric fluids (NVIDIA Flow) composite into the lit HDR scene before TAA, bloom and
        // tone mapping; the post pass below rebinds heaps, root signature and PSO.
        if(m_FluidPass&&!m_CascadeDebug&&!m_MotionDebug)
        {
            copySceneDepth();
            FluidPassTarget target;target.color=m_HdrColor.Get();target.colorState=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            target.depth=m_SceneDepth.Get();target.depthState=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            target.width=target.depthWidth=m_Width;target.height=target.depthHeight=m_Height;
            m_FluidPass(list,target);
        }
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        list->SetGraphicsRootSignature(m_PostRootSignature.Get());
        list->SetPipelineState(m_PostState.Get());
        ID3D12DescriptorHeap* postHeaps[] = {m_PostSrvHeap.Get()};
        list->SetDescriptorHeaps(1, postHeaps);
        auto hdrHandle = m_PostSrvHeap->GetGPUDescriptorHandleForHeapStart();
        auto motionHandle = m_PostSrvHeap->GetGPUDescriptorHandleForHeapStart();
        motionHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 3;
        list->SetGraphicsRootDescriptorTable(3, motionHandle);
        mark(8);
        if (m_TaaEnabled)
        {
            auto previousHandle = motionHandle;
            previousHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * (1 + (1 - m_TaaWrite));
            auto taaRtv = m_TaaRtvHeap->GetCPUDescriptorHandleForHeapStart();
            taaRtv.ptr += static_cast<SIZE_T>(1 + m_TaaWrite) * m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            transition(m_TaaHistory[m_TaaWrite].Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
            list->OMSetRenderTargets(1, &taaRtv, FALSE, nullptr);
            list->SetPipelineState(m_TaaState.Get());
            list->SetGraphicsRootDescriptorTable(0, hdrHandle);
            list->SetGraphicsRootDescriptorTable(4, previousHandle);
            // TAA history lives on the unjittered output grid. Motion vectors
            // still connect the current and previous jittered raster grids.
            const float taaConstants[7] = {m_TaaHistoryValid ? 1.0f : 0.0f, 0,
                m_PreviousJitterUv.x, m_PreviousJitterUv.y, jitterUv.x, jitterUv.y, 0};
            list->SetGraphicsRoot32BitConstants(1, 7, taaConstants, 0);
            list->DrawInstanced(3, 1, 0, 0);
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            transition(m_TaaHistory[m_TaaWrite].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            hdrHandle = motionHandle;
            hdrHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * (1 + m_TaaWrite);
        }
        mark(9);
        if (m_AutoExposure)
        {
            const D3D12_VIEWPORT meterViewport{0, 0, 64, 64, 0, 1};
            const D3D12_RECT meterScissor{0, 0, 64, 64};
            list->RSSetViewports(1, &meterViewport);
            list->RSSetScissorRects(1, &meterScissor);
            transition(m_Meter.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
            const auto meterRtv = m_MeterRtv->GetCPUDescriptorHandleForHeapStart();
            list->OMSetRenderTargets(1, &meterRtv, FALSE, nullptr);
            list->SetPipelineState(m_MeterState.Get());
            list->SetGraphicsRootDescriptorTable(0, hdrHandle);
            list->DrawInstanced(3, 1, 0, 0);
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            transition(m_Meter.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
            D3D12_TEXTURE_COPY_LOCATION source{};
            source.pResource = m_Meter.Get();
            source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            D3D12_TEXTURE_COPY_LOCATION destination{};
            destination.pResource = m_MeterReadback.Get();
            destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            destination.PlacedFootprint = m_MeterFootprint;
            list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
            m_MeterPending = true;
            m_MeterDeltaTime = m_ExposureDeltaTime;
        }
        mark(10);
        auto bloomHandle = m_PostSrvHeap->GetGPUDescriptorHandleForHeapStart();
        bloomHandle.ptr += m_SrvDescriptorSize;
        struct PostConstants { float exposure, strength, threshold, knee, stepX, stepY, motionDebug, filmic; XMFLOAT4 grade; XMFLOAT4 filters; XMFLOAT4 extra; };
        PostConstants post{std::exp2(m_ExposureEV+m_ExposureCompensation), m_BloomEnabled ? m_BloomStrength : 0.0f, 1.0f, 0.5f, 0, 0, m_MotionDebug ? 1.0f : 0.0f,m_FilmicToneMapping?1.f:0.f,m_ColorGrade,m_Filters,{float(m_PostFrame++%4096),0,0,0}};
        if (post.strength > 0)
        {
            const D3D12_VIEWPORT bloomViewport{0,0,static_cast<float>(m_BloomWidth),static_cast<float>(m_BloomHeight),0,1};
            const D3D12_RECT bloomScissor{0,0,static_cast<LONG>(m_BloomWidth),static_cast<LONG>(m_BloomHeight)};
            list->RSSetViewports(1, &bloomViewport);
            list->RSSetScissorRects(1, &bloomScissor);
            const auto pass = [&](UINT destination, D3D12_GPU_DESCRIPTOR_HANDLE source, ID3D12PipelineState* state)
            {
                auto target = m_BloomRtvHeap->GetCPUDescriptorHandleForHeapStart();
                target.ptr += static_cast<SIZE_T>(destination) * m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
                transition(m_Bloom[destination].Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                list->OMSetRenderTargets(1, &target, FALSE, nullptr);
                list->SetPipelineState(state);
                list->SetGraphicsRootDescriptorTable(0, source);
                list->SetGraphicsRoot32BitConstants(1, 7, &post, 0);
                list->DrawInstanced(3, 1, 0, 0);
                list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
                transition(m_Bloom[destination].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            };
            pass(0, hdrHandle, m_BloomExtractState.Get());
            post.stepX = 2.0f / m_BloomWidth;
            pass(1, bloomHandle, m_BloomBlurState.Get());
            auto horizontalHandle = bloomHandle;
            horizontalHandle.ptr += m_SrvDescriptorSize;
            post.stepX = 0; post.stepY = 2.0f / m_BloomHeight;
            pass(0, horizontalHandle, m_BloomBlurState.Get());
        }
        mark(11);
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        list->SetPipelineState(m_PostState.Get());
        list->SetGraphicsRootDescriptorTable(0, hdrHandle);
        list->SetGraphicsRootDescriptorTable(2, bloomHandle);
        list->SetGraphicsRoot32BitConstants(1, 20, &post, 0);
        list->DrawInstanced(3, 1, 0, 0);
        if (m_SsaoDebug)
        {
            ID3D12DescriptorHeap* aoHeaps[] = {m_ShadowSrvHeap.Get()};
            list->SetDescriptorHeaps(1,aoHeaps);
            list->SetGraphicsRootSignature(m_RootSignature.Get());{auto bakedHandle=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*m_BakedDescriptor;list->SetGraphicsRootDescriptorTable(10,bakedHandle);bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*3;list->SetGraphicsRootDescriptorTable(11,bakedHandle);list->SetGraphicsRootConstantBufferView(12,m_DecalConstants[m_ActiveFrame]->GetGPUVirtualAddress());}
            list->SetGraphicsRootDescriptorTable(9,aoHandle);
            list->SetPipelineState(m_AoDebugState.Get());
            list->DrawInstanced(3,1,0,0);
        }
        mark(12);
        cpuMark(4);
        if (gpuTiming)
        {
            list->ResolveQueryData(m_TimestampHeap.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,13,m_TimestampReadback.Get(),0);
            m_ProfilePending = true;
        }
        return true;
    }

    void D3D12Pipeline::FinishFrame(RasterFrame& f)
    {
        using namespace DirectX;
        const Scene& scene = f.scene;
        const XMFLOAT4X4& unjitteredViewProjection = f.unjitteredViewProjection;
        const XMFLOAT3& cameraPosition = f.cameraPosition;
        const auto& frameObjects = f.frameObjects;
        XMFLOAT4X4& viewProjection = f.viewProjection;
        XMFLOAT2& jitterUv = f.jitterUv;
        auto& frameWorlds = f.frameWorlds;
        const auto cpuMark = [&](size_t stage) { CpuMark(f, stage); };
        m_PreviousWorlds.resize(frameObjects.size());
        m_PreviousMorphs=m_CurrentMorphs;m_PreviousMeshes.resize(frameObjects.size());m_PreviousBones.resize(frameObjects.size());
        for (size_t i = 0; i < frameObjects.size(); ++i)
        {
            m_PreviousWorlds[i] = frameWorlds[i];
            m_PreviousMeshes[i] = frameObjects[i].mesh.get();if(frameObjects[i].skeleton)m_PreviousBones[i]=frameObjects[i].skeleton->matrices;
        }
        m_PreviousViewProjection = viewProjection;
        m_PreviousJitterUv = jitterUv;
        m_PreviousUnjittered = unjitteredViewProjection;
        m_PreviousCamera = cameraPosition;
        m_PreviousScene = &scene;
        m_PreviousWindTime = m_WindTime;
        m_MotionHistoryValid = m_TaaEnabled || m_MotionDebug;
        m_TaaHistoryValid = m_TaaEnabled;
        if (m_TaaEnabled) { ++m_TaaFrame; m_TaaWrite = 1 - m_TaaWrite; }
        cpuMark(5);
    }
}
