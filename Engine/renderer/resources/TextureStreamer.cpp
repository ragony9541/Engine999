#include "TextureStreamer.h"
#include "Texture.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/D3D12UploadQueue.h"
#include "Engine/renderer/GraphicsDevice.h"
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
        if(m_Upload)m_Upload->WaitIdle();
    }
    unsigned TextureStreamer::Promote()
    {
        unsigned arrived=0;std::lock_guard lock(m_Mutex);if(!m_Upload)return 0;
        for(size_t i=0;i<m_Uploading.size();){auto& upload=m_Uploading[i];if(!m_Upload->Completed(upload.fence)){++i;continue;}
            if(upload.generation==m_Generation){auto& slot=m_Resident[upload.request];if(slot&&slot!=upload.texture)m_Retired.push_back({slot,4});slot=upload.texture;++arrived;}m_InFlight.erase(upload.request);m_Uploading.erase(m_Uploading.begin()+i);}
        return arrived;
    }
    bool TextureStreamer::Requeue(const TextureRequest& request)
    {
        if(!m_InFlight.emplace(request,true).second)return false;m_Queue.push_back(request);m_Wake.notify_one();return true;
    }
    void TextureStreamer::Adjust()
    {
        std::lock_guard lock(m_Mutex);
        for(size_t i=0;i<m_Retired.size();)if(--m_Retired[i].pumps==0)m_Retired.erase(m_Retired.begin()+i);else ++i;
        if(++m_Pumps<m_NextAdjust)return;
        auto area=[](const std::shared_ptr<const Texture>& t){return t->Width()*t->Height();};
        if(m_Pressure>.95f){
            const TextureRequest* largest=nullptr;std::uint64_t best=0;
            for(auto& [request,texture]:m_Resident){if(!texture||m_InFlight.count(request)||m_Drop[request]>=2)continue;if(std::min(texture->Width(),texture->Height())<1024)continue;if(area(texture)>best){best=area(texture);largest=&request;}}
            if(largest){const auto request=*largest;++m_Drop[request];if(Requeue(request)){++m_Downgrades;m_NextAdjust=m_Pumps+30;}}
        }else if(m_Pressure<.7f){
            for(auto& [request,drop]:m_Drop)if(drop&&!m_InFlight.count(request)&&m_Resident.count(request)){--drop;if(Requeue(request)){++m_Upgrades;m_NextAdjust=m_Pumps+30;}break;}
        }
    }
    void TextureStreamer::Run()
    {
        // Decoding must not compete with the render and game threads.
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        std::unique_lock lock(m_Mutex);
        while(true){
            m_Wake.wait(lock,[&]{return m_Stop||!m_Queue.empty();});if(m_Stop)return;
            DecodeOne(lock);
        }
    }
    void TextureStreamer::DecodeOne(std::unique_lock<std::mutex>& lock)
    {
        auto request=m_Queue.front();m_Queue.pop_front();const auto generation=m_Generation;++m_Decoding;lock.unlock();
        Ready ready{request,nullptr,{},generation};
        try{ready.data=Texture::Decode(request.path,request.colorSpace,request.alphaCutoff);}
        catch(const std::exception& e){ready.error=e.what();}
        lock.lock();--m_Decoding;
        // Clear() already forgot older generations; their results are dropped.
        if(generation==m_Generation)m_Ready.push_back(std::move(ready));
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
    std::shared_ptr<const Texture> TextureStreamer::Adopt(const TextureRequest& request,std::shared_ptr<const Texture> texture)
    {
        std::lock_guard lock(m_Mutex);return m_Resident.emplace(request,std::move(texture)).first->second;
    }
    std::shared_ptr<const Texture> TextureStreamer::Load(const GraphicsDevice& device,GraphicsContext& context,const TextureRequest& request)
    {
        if(request.Empty())return {};if(auto resident=Find(request))return resident;
        std::shared_ptr<const Texture> texture=Texture::LoadFromFile(device,context,request.path,request.colorSpace,request.alphaCutoff);
        std::lock_guard lock(m_Mutex);return m_Resident.emplace(request,texture).first->second;
    }
    unsigned TextureStreamer::Pump(const GraphicsDevice& device,GraphicsContext& context,double budgetMilliseconds)
    {
        const auto start=std::chrono::steady_clock::now();
        // D3D11 creates textures with their data: they are resident at once (no copy queue).
        const bool d3d12=device.Backend()==GraphicsBackend::D3D12;
        if(d3d12&&!m_Upload)m_Upload=std::make_unique<D3D12UploadQueue>(static_cast<const D3D12Device&>(device).GetDevice());
        unsigned arrived=Promote();std::vector<Uploading> staged;
        if(m_PressureOverride>=0)m_Pressure=m_PressureOverride;else{const auto memory=device.QueryVideoMemory();m_Pressure=memory.budget?float(double(memory.usage)/double(memory.budget)):0.f;}
        const unsigned drop=m_Pressure>.95f?2u:m_Pressure>.85f?1u:0u;Adjust();
        while(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()<budgetMilliseconds){
            Ready ready;
            {std::lock_guard lock(m_Mutex);if(m_Ready.empty())break;ready=std::move(m_Ready.front());m_Ready.erase(m_Ready.begin());}
            if(!ready.error.empty()){std::lock_guard lock(m_Mutex);m_InFlight.erase(ready.request);throw std::runtime_error("Texture streaming failed for "+ready.request.path.u8string()+": "+ready.error);}
            {unsigned wanted=drop;{std::lock_guard lock(m_Mutex);auto found=m_Drop.find(ready.request);if(found!=m_Drop.end())wanted=found->second;}
             const unsigned applied=wanted?Texture::DropTopMips(*ready.data,wanted,512):0;std::lock_guard lock(m_Mutex);m_Dropped[ready.request]=applied;if(!m_Drop.count(ready.request))m_Drop[ready.request]=applied;}
            auto texture=Texture::Create(device,context,*ready.data,m_Upload.get());
            if(!d3d12){std::lock_guard lock(m_Mutex);if(ready.generation==m_Generation){auto& slot=m_Resident[ready.request];if(slot&&slot!=texture)m_Retired.push_back({slot,4});slot=texture;++arrived;}m_InFlight.erase(ready.request);continue;}
            staged.push_back({ready.request,std::move(texture),0,ready.generation});
        }
        if(!staged.empty()){const auto fence=m_Upload->Submit();std::lock_guard lock(m_Mutex);for(auto& upload:staged){upload.fence=fence;m_Uploading.push_back(std::move(upload));}}
        return arrived;
    }
    void TextureStreamer::Flush(const GraphicsDevice& device,GraphicsContext& context,const std::function<void(std::size_t,std::size_t)>& progress)
    {
        // The caller waits anyway: helpers at normal priority decode beside the background workers
        // on every free core (Zero Day: ~480 textures took 21 s on the 4 background workers alone).
        std::vector<std::thread> helpers;const unsigned cores=std::max(1u,std::thread::hardware_concurrency());
        for(unsigned i=unsigned(m_Workers.size())+1;i<cores;++i)helpers.emplace_back([this]{std::unique_lock lock(m_Mutex);while(!m_Stop&&!m_Queue.empty())DecodeOne(lock);});
        struct Join{std::vector<std::thread>& threads;~Join(){for(auto& t:threads)t.join();}} join{helpers};
        std::size_t total=Pending();auto last=std::chrono::steady_clock::now();
        while(true){
            // Short pumps between progress reports keep a loading screen alive.
            Pump(device,context,progress?50:1e9);
            std::unique_lock lock(m_Mutex);if(m_Queue.empty()&&!m_Decoding&&m_Ready.empty()&&m_Uploading.empty())return;
            const bool uploading=m_Ready.empty()&&!m_Uploading.empty();const std::size_t pending=m_InFlight.size();lock.unlock();
            total=std::max(total,pending);
            if(progress&&std::chrono::steady_clock::now()-last>=std::chrono::milliseconds(33)){last=std::chrono::steady_clock::now();progress(total-pending,total);}
            if(uploading&&m_Upload)m_Upload->WaitIdle();else std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    void TextureStreamer::Clear()
    {
        // In-flight copies still write their destinations; finish them before releasing.
        if(m_Upload)m_Upload->WaitIdle();
        std::lock_guard lock(m_Mutex);++m_Generation;m_Queue.clear();m_Ready.clear();m_InFlight.clear();m_Resident.clear();m_Uploading.clear();m_Drop.clear();m_Dropped.clear();m_Retired.clear();
    }
    std::size_t TextureStreamer::Resident()const{std::lock_guard lock(m_Mutex);return m_Resident.size();}
    std::size_t TextureStreamer::Pending()const{std::lock_guard lock(m_Mutex);return m_InFlight.size();}
    std::size_t TextureStreamer::Reduced()const{std::lock_guard lock(m_Mutex);std::size_t n=0;for(auto& [request,dropped]:m_Dropped)n+=dropped>0&&m_Resident.count(request);return n;}
    bool TextureStreamer::Apply(Material& material)const
    {
        bool changed=false;
        for(unsigned slot=0;slot<Material::TextureSlots;++slot){auto& texture=material.TextureSlot(slot);const auto& request=material.textureRequests[slot];
            if(request.Empty())continue;if(auto resident=Find(request);resident&&resident!=texture){texture=resident;changed=true;}}
        return changed;
    }
}
