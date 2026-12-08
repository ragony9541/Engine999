//core
#include "Engine/core/Log.h"

//renderer
#include "D3D12CommandContext.h"
#include "Engine/core/CrashReport.h"
#include "D3D12Dlss.h"
#include "D3D12Pipeline.h"
#include "D3D12RtRenderer.h"
#include "D3D12DisplayScaler.h"
#include "D3D12FrameOverlay.h"

#include <stdexcept>
#include <limits>
#include <chrono>
#include <cstring>
#include <algorithm>

namespace e999
{
    void D3D12CommandContext::UploadBufferData(ID3D12Resource* destination,const void* data,UINT64 sizeInBytes,D3D12_RESOURCE_STATES finalState)
    {
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;heap.CreationNodeMask=heap.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC description{};description.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;description.Height=description.DepthOrArraySize=description.MipLevels=1;description.SampleDesc.Count=1;description.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if(!m_BatchDepth){
            description.Width=sizeInBytes;Microsoft::WRL::ComPtr<ID3D12Resource> upload;
            if(FAILED(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&description,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(upload.GetAddressOf()))))throw std::runtime_error("Upload buffer creation failed.");
            void* mapped=nullptr;const D3D12_RANGE none{0,0};if(FAILED(upload->Map(0,&none,&mapped)))throw std::runtime_error("Upload buffer map failed.");
            std::memcpy(mapped,data,size_t(sizeInBytes));const D3D12_RANGE written{0,SIZE_T(sizeInBytes)};upload->Unmap(0,&written);
            UploadBuffer(destination,upload.Get(),sizeInBytes,finalState);return;
        }
        if(m_BatchBytes+sizeInBytes>(256ull<<20)&&m_BatchBytes)FlushUploadBatch();
        if(!m_BatchRecording){
            if(!m_BatchAllocator){if(FAILED(m_Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(m_BatchAllocator.GetAddressOf())))||FAILED(m_Device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,m_BatchAllocator.Get(),nullptr,IID_PPV_ARGS(m_BatchList.GetAddressOf()))))throw std::runtime_error("Upload batch command list creation failed.");}
            else if(FAILED(m_BatchAllocator->Reset())||FAILED(m_BatchList->Reset(m_BatchAllocator.Get(),nullptr)))throw std::runtime_error("Upload batch reset failed.");
            m_BatchRecording=true;
        }
        const UINT64 aligned=(sizeInBytes+15)&~15ull;
        if(!m_BatchMapped||m_BatchChunkUsed+aligned>m_BatchChunkSize){
            m_BatchChunkSize=std::max<UINT64>(64ull<<20,aligned);m_BatchChunkUsed=0;description.Width=m_BatchChunkSize;Microsoft::WRL::ComPtr<ID3D12Resource> chunk;
            if(FAILED(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&description,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(chunk.GetAddressOf()))))throw std::runtime_error("Upload batch staging creation failed.");
            void* mapped=nullptr;const D3D12_RANGE none{0,0};if(FAILED(chunk->Map(0,&none,&mapped)))throw std::runtime_error("Upload batch staging map failed.");
            m_BatchMapped=static_cast<unsigned char*>(mapped);m_BatchStaging.push_back(std::move(chunk));
        }
        std::memcpy(m_BatchMapped+m_BatchChunkUsed,data,size_t(sizeInBytes));
        m_BatchList->CopyBufferRegion(destination,0,m_BatchStaging.back().Get(),m_BatchChunkUsed,sizeInBytes);m_BatchTargets.emplace_back(destination);
        if(finalState!=D3D12_RESOURCE_STATE_COPY_DEST){D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={destination,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COPY_DEST,finalState};m_BatchList->ResourceBarrier(1,&barrier);}
        m_BatchChunkUsed+=aligned;m_BatchBytes+=aligned;
    }
    void D3D12CommandContext::BeginUploadBatch(){++m_BatchDepth;}
    void D3D12CommandContext::EndUploadBatch(){if(!m_BatchDepth)return;if(--m_BatchDepth==0)FlushUploadBatch();}
    void D3D12CommandContext::FlushUploadBatch()
    {
        if(m_BatchRecording){
            m_BatchRecording=false;if(FAILED(m_BatchList->Close()))throw std::runtime_error("Upload batch close failed.");
            ID3D12CommandList* lists[]={m_BatchList.Get()};m_CommandQueue->ExecuteCommandLists(1,lists);WaitForGpu();
        }
        for(auto& chunk:m_BatchStaging)chunk->Unmap(0,nullptr);
        m_BatchStaging.clear();m_BatchTargets.clear();m_BatchMapped=nullptr;m_BatchChunkSize=m_BatchChunkUsed=m_BatchBytes=0;
    }
    void D3D12CommandContext::ExecuteCompute(const std::function<void(ID3D12GraphicsCommandList*)>& record){WaitForGpu();if(FAILED(m_CommandAllocator->Reset())||FAILED(m_CommandList->Reset(m_CommandAllocator.Get(),nullptr)))throw std::runtime_error("Compute command reset failed.");record(m_CommandList.Get());if(FAILED(m_CommandList->Close()))throw std::runtime_error("Compute command close failed.");ID3D12CommandList* lists[]={m_CommandList.Get()};m_CommandQueue->ExecuteCommandLists(1,lists);WaitForGpu();}
    void D3D12CommandContext::MakeComputeReadable(ID3D12Resource* texture)
    {
        WaitForGpu();
        if(FAILED(m_CommandAllocator->Reset()) || FAILED(m_CommandList->Reset(m_CommandAllocator.Get(),nullptr))) throw std::runtime_error("RT texture transition reset failed.");
        D3D12_RESOURCE_BARRIER b{}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={texture,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
        m_CommandList->ResourceBarrier(1,&b);
        if(FAILED(m_CommandList->Close())) throw std::runtime_error("RT texture transition close failed.");
        ID3D12CommandList* lists[]={m_CommandList.Get()}; m_CommandQueue->ExecuteCommandLists(1,lists); WaitForGpu();
    }
    void D3D12CommandContext::RenderRt(ID3D12Resource* back,D3D12RtRenderer& renderer,const Scene& scene,const DirectX::XMFLOAT4X4& vp,const DirectX::XMFLOAT3& eye,bool asynchronous,D3D12DisplayScaler* display,ID3D12Resource* displayBack)
    {
        auto& frame=m_Frames[m_NextFrame]; WaitForFence(frame.fence); renderer.Complete(m_NextFrame);
        const auto begin=std::chrono::steady_clock::now();
        if(FAILED(frame.allocator->Reset()) || FAILED(m_CommandList->Reset(frame.allocator.Get(),nullptr))) throw std::runtime_error("RT frame reset failed.");
        if(renderer.Dlss())renderer.Dlss()->SimulationEnd();renderer.Record(m_CommandList.Get(),back,scene,vp,eye,m_NextFrame);
        if(display) display->Record(m_CommandList.Get(),displayBack,display->preserveAspect);
        const bool overlay=m_Overlay&&m_Overlay->Visible();if(overlay)m_Overlay->Record(m_CommandList.Get(),display?displayBack:back,renderer.FrameGenerationRequested());
        renderer.TagGeneration(m_CommandList.Get(),display?displayBack:back,display?display->preserveAspect:true,overlay?m_Overlay->Hudless():nullptr,overlay?m_Overlay->Layer():nullptr);
        if(FAILED(m_CommandList->Close())) throw std::runtime_error("RT frame close failed.");
        if(renderer.Dlss())renderer.Dlss()->Submit(false);ID3D12CommandList* lists[]={m_CommandList.Get()}; m_CommandQueue->ExecuteCommandLists(1,lists);if(renderer.Dlss())renderer.Dlss()->Submit(true);
        renderer.Submitted(m_CommandQueue.Get());
        m_LastCpuRecordMilliseconds=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
        frame.fence=++m_FenceValue; if(FAILED(m_CommandQueue->Signal(m_Fence.Get(),frame.fence))) throw std::runtime_error("RT fence signal failed.");
        const UINT slot=m_NextFrame; m_NextFrame=(m_NextFrame+1)%UINT(m_Frames.size());
        if(!asynchronous) { WaitForFence(frame.fence); renderer.Complete(slot); }
    }
    void D3D12CommandContext::RenderOverlay(ID3D12Resource* back)
    {
        auto& frame=m_Frames[m_NextFrame]; WaitForFence(frame.fence);
        if(FAILED(frame.allocator->Reset()) || FAILED(m_CommandList->Reset(frame.allocator.Get(),nullptr))) throw std::runtime_error("Overlay frame reset failed.");
        if(m_Overlay&&m_Overlay->Visible())m_Overlay->Record(m_CommandList.Get(),back,false);
        if(FAILED(m_CommandList->Close())) throw std::runtime_error("Overlay frame close failed.");
        ID3D12CommandList* lists[]={m_CommandList.Get()}; m_CommandQueue->ExecuteCommandLists(1,lists);
        frame.fence=++m_FenceValue; if(FAILED(m_CommandQueue->Signal(m_Fence.Get(),frame.fence))) throw std::runtime_error("Overlay fence signal failed.");
        m_NextFrame=(m_NextFrame+1)%UINT(m_Frames.size());
    }
    void D3D12CommandContext::UploadTexture(ID3D12Resource* destination,
        ID3D12Resource* source, const std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT>& footprints)
    {
        if (FAILED(m_CommandAllocator->Reset()))
            throw std::runtime_error("Texture command allocator reset failed.");
        if (FAILED(m_CommandList->Reset(m_CommandAllocator.Get(), nullptr)))
            throw std::runtime_error("Texture command list reset failed.");
        D3D12_TEXTURE_COPY_LOCATION target{};
        target.pResource = destination;
        target.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION upload{};
        upload.pResource = source;
        upload.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        for (UINT mip = 0; mip < static_cast<UINT>(footprints.size()); ++mip)
        {
            target.SubresourceIndex = mip;
            upload.PlacedFootprint = footprints[mip];
            m_CommandList->CopyTextureRegion(&target, 0, 0, 0, &upload, nullptr);
        }
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = destination;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        m_CommandList->ResourceBarrier(1, &barrier);
        if (FAILED(m_CommandList->Close()))
            throw std::runtime_error("Texture command list close failed.");
        ID3D12CommandList* lists[] = { m_CommandList.Get() };
        m_CommandQueue->ExecuteCommandLists(1, lists);
        WaitForGpu();
    }

    void D3D12CommandContext::UploadBuffer(
        ID3D12Resource* destination,
        ID3D12Resource* source,
        UINT64 sizeInBytes,
        D3D12_RESOURCE_STATES finalState
    )
    {
        if (FAILED(m_CommandAllocator->Reset()))
        {
            throw std::runtime_error("Command allocator reset failed.");
        }

        if (FAILED(m_CommandList->Reset(m_CommandAllocator.Get(), nullptr)))
        {
            throw std::runtime_error("Command list reset failed.");
        }

        m_CommandList->CopyBufferRegion(destination, 0, source, 0, sizeInBytes);

        if (finalState != D3D12_RESOURCE_STATE_COPY_DEST)
        {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = destination;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            barrier.Transition.StateAfter = finalState;
            m_CommandList->ResourceBarrier(1, &barrier);
        }

        if (FAILED(m_CommandList->Close()))
        {
            throw std::runtime_error("Upload command list close failed.");
        }

        ID3D12CommandList* lists[] = { m_CommandList.Get() };
        m_CommandQueue->ExecuteCommandLists(1, lists);
        WaitForGpu();
    }

    void D3D12CommandContext::RenderCustom(ID3D12Resource* target, const std::function<void(ID3D12GraphicsCommandList*, unsigned)>& record,
        bool asynchronous, D3D12DisplayScaler* display, ID3D12Resource* displayBack)
    {
        auto& frame = m_Frames[m_NextFrame];
        WaitForFence(frame.fence);
        const auto recordStart = std::chrono::steady_clock::now();
        if (FAILED(frame.allocator->Reset())) throw std::runtime_error("Command allocator reset failed.");
        if (FAILED(m_CommandList->Reset(frame.allocator.Get(), nullptr))) throw std::runtime_error("Command list reset failed.");
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = target;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        m_CommandList->ResourceBarrier(1, &barrier);
        record(m_CommandList.Get(), m_NextFrame);
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        m_CommandList->ResourceBarrier(1, &barrier);
        if (display) display->Record(m_CommandList.Get(), displayBack, display->preserveAspect);
        if (m_Overlay && m_Overlay->Visible()) m_Overlay->Record(m_CommandList.Get(), display ? displayBack : target, false);
        if (FAILED(m_CommandList->Close())) throw std::runtime_error("Command list close failed.");
        ID3D12CommandList* lists[] = {m_CommandList.Get()};
        m_CommandQueue->ExecuteCommandLists(1, lists);
        m_LastCpuRecordMilliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - recordStart).count();
        frame.fence = ++m_FenceValue;
        if (FAILED(m_CommandQueue->Signal(m_Fence.Get(), frame.fence))) throw std::runtime_error("Frame fence signal failed.");
        m_NextFrame = (m_NextFrame + 1) % static_cast<UINT>(m_Frames.size());
        if (!asynchronous) WaitForFence(frame.fence);
    }

    void D3D12CommandContext::RenderScene(
        ID3D12Resource* backBuffer,
        D3D12_CPU_DESCRIPTOR_HANDLE rtv,
        const float (&color)[4],
        D3D12Pipeline& pipeline,
        const Scene& scene, const DirectX::XMFLOAT4X4& viewProjection, const DirectX::XMFLOAT3& cameraPosition,
        bool asynchronous,D3D12DisplayScaler* display,ID3D12Resource* displayBack
    )
    {
        auto& frame = m_Frames[m_NextFrame];
        WaitForFence(frame.fence);
        const auto recordStart = std::chrono::steady_clock::now();
        pipeline.BeginFrame(m_NextFrame);
        if (FAILED(frame.allocator->Reset()))
        {
            throw std::runtime_error("Command allocator reset failed.");
        }

        if (FAILED(m_CommandList->Reset(frame.allocator.Get(), nullptr)))
        {
            throw std::runtime_error("Command list reset failed.");
        }

        // Switch the display buffer into a state that permits rendering.
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = backBuffer;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        m_CommandList->ResourceBarrier(1, &barrier);


        m_CommandList->SetPipelineState(pipeline.GetState());
        pipeline.DrawScene(m_CommandList.Get(), backBuffer, rtv, scene, viewProjection, cameraPosition, color);

        // Present requires the buffer to be back in the presentation state.
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        m_CommandList->ResourceBarrier(1, &barrier);

        if(display) display->Record(m_CommandList.Get(),displayBack,display->preserveAspect);
        if(m_Overlay&&m_Overlay->Visible())m_Overlay->Record(m_CommandList.Get(),display?displayBack:backBuffer,false);
        if (FAILED(m_CommandList->Close()))
        {
            throw std::runtime_error("Command list close failed.");
        }

        ID3D12CommandList* lists[] = { m_CommandList.Get() };
        m_CommandQueue->ExecuteCommandLists(1, lists);

        m_LastCpuRecordMilliseconds = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - recordStart).count();
        frame.fence = ++m_FenceValue;
        if (FAILED(m_CommandQueue->Signal(m_Fence.Get(), frame.fence)))
            throw std::runtime_error("Frame fence signal failed.");
        m_NextFrame = (m_NextFrame + 1) % static_cast<UINT>(m_Frames.size());
        if (!asynchronous)
        {
            WaitForFence(frame.fence);
            pipeline.CompleteExposure();
            pipeline.CompleteGpuProfile();
        }
    }

    D3D12CommandContext::~D3D12CommandContext()
    {
        // Also drain on exceptional exits before allocators are released.
        try { if (m_CommandQueue && m_Fence) WaitForGpu(); } catch (...) {}
        if (m_FenceEvent != nullptr)
        {
            CloseHandle(m_FenceEvent);
        }
    }

    void D3D12CommandContext::WaitForGpu()
    {
        const UINT64 targetValue = ++m_FenceValue;

        HRESULT result = m_CommandQueue->Signal(
            m_Fence.Get(),
            targetValue
        );

        if (FAILED(result))
        {
            throw std::runtime_error("Fence signal failed.");
        }

        WaitForFence(targetValue);
    }

    void D3D12CommandContext::WaitForFence(UINT64 targetValue)
    {
        const UINT64 completedValue = m_Fence->GetCompletedValue();

        if (completedValue == (std::numeric_limits<UINT64>::max)())
        {
            throw std::runtime_error(crash::Describe("GPU device removed."));
        }

        if (completedValue >= targetValue)
        {
            return;
        }

        const HRESULT result = m_Fence->SetEventOnCompletion(
            targetValue,
            m_FenceEvent
        );

        if (FAILED(result))
        {
            throw std::runtime_error("Fence event registration failed.");
        }

        const DWORD waitResult = WaitForSingleObject(
            m_FenceEvent,
            INFINITE
        );

        if (waitResult != WAIT_OBJECT_0)
        {
            throw std::runtime_error("GPU wait failed.");
        }

        if (m_Fence->GetCompletedValue()
            == (std::numeric_limits<UINT64>::max)())
        {
            throw std::runtime_error(crash::Describe("GPU device removed during wait."));
        }
    }

    void D3D12CommandContext::BuildAccelerationStructures(
        const std::vector<D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC>& builds)
    {
        if (builds.empty()) return;
        WaitForGpu();
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> list;
        if (FAILED(m_CommandList.As(&list))) throw std::runtime_error("DXR command list unavailable.");
        if (FAILED(m_CommandAllocator->Reset()) || FAILED(m_CommandList->Reset(m_CommandAllocator.Get(),nullptr)))
            throw std::runtime_error("DXR command reset failed.");
        for (const auto& build : builds)
        {
            list->BuildRaytracingAccelerationStructure(&build,0,nullptr);
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            list->ResourceBarrier(1,&barrier);
        }
        if (FAILED(list->Close())) throw std::runtime_error("DXR command close failed.");
        ID3D12CommandList* lists[] = {list.Get()};
        m_CommandQueue->ExecuteCommandLists(1,lists);
        WaitForGpu();
    }

    D3D12CommandContext::D3D12CommandContext(
        const D3D12Device& device
    ) : m_Device(device.GetDevice())
    {
        HRESULT result = device.GetDevice()->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(m_CommandAllocator.GetAddressOf())
        );

        if (FAILED(result))
        {
            throw std::runtime_error(
                "Command allocator creation failed."
            );
        }

        Log::Info("D3D12 command allocator created.");
        for (auto& frame : m_Frames)
        {
            if (FAILED(device.GetDevice()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(frame.allocator.GetAddressOf()))))
                throw std::runtime_error("Frame command allocator creation failed.");
        }

        result = device.GetDevice()->CreateCommandList(
            0,
            D3D12_COMMAND_LIST_TYPE_DIRECT,
            m_CommandAllocator.Get(),
            nullptr,
            IID_PPV_ARGS(m_CommandList.GetAddressOf())
        );

        if (FAILED(result))
        {
            throw std::runtime_error(
                "Command list creation failed."
            );
        }

        result = m_CommandList->Close();

        if (FAILED(result))
        {
            throw std::runtime_error(
                "Initial command list close failed."
            );
        }

        Log::Info("D3D12 command list created.");

        m_CommandQueue = device.GetCommandQueue();

        result = device.GetDevice()->CreateFence(
            0,
            D3D12_FENCE_FLAG_NONE,
            IID_PPV_ARGS(m_Fence.GetAddressOf())
        );

        if (FAILED(result))
        {
            throw std::runtime_error("Fence creation failed.");
        }

        m_FenceEvent = CreateEventW(
            nullptr,
            FALSE,
            FALSE,
            nullptr
        );

        if (m_FenceEvent == nullptr)
        {
            throw std::runtime_error("Fence event creation failed.");
        }

        Log::Info("D3D12 fence created.");
    }
}

