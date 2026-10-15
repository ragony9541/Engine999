#include "D3D12UploadQueue.h"
#include <stdexcept>

namespace e999
{
    namespace { void Check(HRESULT result,const char* message){if(FAILED(result))throw std::runtime_error(message);} }

    D3D12UploadQueue::D3D12UploadQueue(ID3D12Device* device):m_Device(device)
    {
        D3D12_COMMAND_QUEUE_DESC desc{};desc.Type=D3D12_COMMAND_LIST_TYPE_COPY;
        Check(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&m_Queue)),"Copy queue creation failed.");m_Queue->SetName(L"E999 streaming copy queue");
        Check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&m_Fence)),"Copy fence creation failed.");
        m_Event=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!m_Event)throw std::runtime_error("Copy fence event creation failed.");
    }
    D3D12UploadQueue::~D3D12UploadQueue()
    {
        try{if(m_Open)Submit();WaitIdle();}catch(...){}
        if(m_Event)CloseHandle(m_Event);
    }
    void D3D12UploadQueue::Begin()
    {
        if(m_Open)return;Retire();
        if(!m_FreeAllocators.empty()){m_Recording.allocator=m_FreeAllocators.back();m_FreeAllocators.pop_back();Check(m_Recording.allocator->Reset(),"Copy allocator reset failed.");}
        else Check(m_Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COPY,IID_PPV_ARGS(&m_Recording.allocator)),"Copy allocator creation failed.");
        if(!m_List)Check(m_Device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_COPY,m_Recording.allocator.Get(),nullptr,IID_PPV_ARGS(&m_List)),"Copy list creation failed.");
        else Check(m_List->Reset(m_Recording.allocator.Get(),nullptr),"Copy list reset failed.");
        m_Open=true;
    }
    void D3D12UploadQueue::CopyTexture(ID3D12Resource* destination,Microsoft::WRL::ComPtr<ID3D12Resource> upload,const std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT>& footprints)
    {
        Begin();
        D3D12_TEXTURE_COPY_LOCATION target{};target.pResource=destination;target.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION source{};source.pResource=upload.Get();source.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        for(UINT mip=0;mip<UINT(footprints.size());++mip){target.SubresourceIndex=mip;source.PlacedFootprint=footprints[mip];m_List->CopyTextureRegion(&target,0,0,0,&source,nullptr);}
        m_Recording.uploads.push_back(std::move(upload));
    }
    UINT64 D3D12UploadQueue::Submit()
    {
        if(!m_Open)return m_FenceValue;
        Check(m_List->Close(),"Copy list close failed.");ID3D12CommandList* lists[]={m_List.Get()};m_Queue->ExecuteCommandLists(1,lists);
        m_Recording.fence=++m_FenceValue;Check(m_Queue->Signal(m_Fence.Get(),m_Recording.fence),"Copy fence signal failed.");
        m_InFlight.push_back(std::move(m_Recording));m_Recording={};m_Open=false;return m_FenceValue;
    }
    bool D3D12UploadQueue::Completed(UINT64 fence)const{return m_Fence->GetCompletedValue()>=fence;}
    void D3D12UploadQueue::Retire()
    {
        const UINT64 done=m_Fence->GetCompletedValue();
        while(!m_InFlight.empty()&&m_InFlight.front().fence<=done){m_FreeAllocators.push_back(m_InFlight.front().allocator);m_InFlight.pop_front();}
    }
    void D3D12UploadQueue::WaitIdle()
    {
        if(m_Fence->GetCompletedValue()<m_FenceValue){Check(m_Fence->SetEventOnCompletion(m_FenceValue,m_Event),"Copy fence wait failed.");WaitForSingleObject(m_Event,INFINITE);}
        Retire();
    }
}
