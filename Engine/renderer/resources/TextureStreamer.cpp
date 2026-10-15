#include "TextureStreamer.h"
#include "Texture.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace e999
{
    TextureStreamer::TextureStreamer(unsigned workers)
    {
        if(!workers)workers=std::clamp(std::thread::hardware_concurrency()/4,1u,4u);
        for(unsigned i=0;i<workers;++i)m_Workers.emplace_back([this]{Run();});
    }
    TextureStreamer::~TextureStreamer()
    {
        {std::lock_guard lock(m_Mutex);m_Stop=true;m_Queue.clear();}
        m_Wake.notify_all();for(auto& worker:m_Workers)worker.join();
    }
    void TextureStreamer::Run()
    {
        // Decoding must not compete with the render and game threads.
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        std::unique_lock lock(m_Mutex);
        while(true){
            m_Wake.wait(lock,[&]{return m_Stop||!m_Queue.empty();});if(m_Stop)return;
            auto request=m_Queue.front();m_Queue.pop_front();const auto generation=m_Generation;++m_Decoding;lock.unlock();
            Ready ready{request,nullptr,{},generation};
            try{ready.data=Texture::Decode(request.path,request.colorSpace,request.alphaCutoff);}
            catch(const std::exception& e){ready.error=e.what();}
            lock.lock();--m_Decoding;
            // Clear() already forgot older generations; their results are dropped.
            if(generation==m_Generation)m_Ready.push_back(std::move(ready));
        }
    }
    std::shared_ptr<const Texture> TextureStreamer::Find(const TextureRequest& request)const
    {
        std::lock_guard lock(m_Mutex);auto found=m_Resident.find(request);return found==m_Resident.end()?nullptr:found->second;
    }
    void TextureStreamer::Request(const TextureRequest& request)
    {
        if(request.Empty())return;
        {std::lock_guard lock(m_Mutex);if(m_Resident.count(request)||!m_InFlight.emplace(request,true).second)return;m_Queue.push_back(request);}
        m_Wake.notify_one();
    }
    std::shared_ptr<const Texture> TextureStreamer::Load(const D3D12Device& device,D3D12CommandContext& context,const TextureRequest& request)
    {
        if(request.Empty())return {};if(auto resident=Find(request))return resident;
        std::shared_ptr<const Texture> texture=Texture::LoadFromFile(device,context,request.path,request.colorSpace,request.alphaCutoff);
        std::lock_guard lock(m_Mutex);return m_Resident.emplace(request,texture).first->second;
    }
    unsigned TextureStreamer::Pump(const D3D12Device& device,D3D12CommandContext& context,double budgetMilliseconds)
    {
        const auto start=std::chrono::steady_clock::now();unsigned arrived=0;
        while(true){
            Ready ready;
            {std::lock_guard lock(m_Mutex);if(m_Ready.empty())break;ready=std::move(m_Ready.front());m_Ready.erase(m_Ready.begin());m_InFlight.erase(ready.request);}
            if(!ready.error.empty())throw std::runtime_error("Texture streaming failed for "+ready.request.path.u8string()+": "+ready.error);
            std::shared_ptr<const Texture> texture=Texture::Create(device,context,*ready.data);
            {std::lock_guard lock(m_Mutex);if(ready.generation==m_Generation){m_Resident[ready.request]=texture;++arrived;}}
            if(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()>=budgetMilliseconds)break;
        }
        return arrived;
    }
    void TextureStreamer::Flush(const D3D12Device& device,D3D12CommandContext& context)
    {
        while(true){
            Pump(device,context,1e9);
            std::unique_lock lock(m_Mutex);if(m_Queue.empty()&&!m_Decoding&&m_Ready.empty())return;
            lock.unlock();std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    void TextureStreamer::Clear()
    {
        std::lock_guard lock(m_Mutex);++m_Generation;m_Queue.clear();m_Ready.clear();m_InFlight.clear();m_Resident.clear();
    }
    std::size_t TextureStreamer::Resident()const{std::lock_guard lock(m_Mutex);return m_Resident.size();}
    std::size_t TextureStreamer::Pending()const{std::lock_guard lock(m_Mutex);return m_InFlight.size();}
    bool TextureStreamer::Apply(Material& material)const
    {
        bool changed=false;
        for(unsigned slot=0;slot<4;++slot){auto& texture=material.TextureSlot(slot);const auto& request=material.textureRequests[slot];
            if(texture||request.Empty())continue;if(auto resident=Find(request)){texture=resident;changed=true;}}
        return changed;
    }
}
