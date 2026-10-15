#include "TextureCooking.h"
#include "Engine/core/FileRetry.h"
#include <DirectXTex.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <windows.h>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>

namespace e999::texturecook
{
    namespace
    {
        DXGI_FORMAT SourceFormat(TextureColorSpace space){return space==TextureColorSpace::SRGB?DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:DXGI_FORMAT_R8G8B8A8_UNORM;}
        DXGI_FORMAT CookedFormat(TextureColorSpace space){return space==TextureColorSpace::SRGB?DXGI_FORMAT_BC7_UNORM_SRGB:DXGI_FORMAT_BC7_UNORM;}
        // D3D11 device for the GPU BC7 encoder, scoped to one cook; null means CPU encode.
        // A thread_local device released during process exit hung the editor's shutdown.
        Microsoft::WRL::ComPtr<ID3D11Device> EncoderDevice()
        {
            Microsoft::WRL::ComPtr<ID3D11Device> device;const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_0};
            if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,levels,1,D3D11_SDK_VERSION,&device,nullptr,nullptr)))device.Reset();
            return device;
        }
        class Worker
        {
        public:
            ~Worker(){{std::lock_guard lock(m_Mutex);m_Stop=true;m_Jobs.clear();}m_Wake.notify_all();if(m_Thread.joinable())m_Thread.join();}
            void Enable(bool enabled){std::lock_guard lock(m_Mutex);wchar_t value[8]{};m_Enabled=enabled&&!(GetEnvironmentVariableW(L"E999_TEXTURE_COOK",value,8)&&value[0]==L'0');}
            void Queue(const std::filesystem::path& source,TextureColorSpace space,float cutoff)
            {
                std::lock_guard lock(m_Mutex);if(!m_Enabled||m_Stop)return;
                if(!m_Pending.insert(CompanionPath(source,space,cutoff).wstring()).second)return;
                m_Jobs.push_back({source,space,cutoff});if(!m_Thread.joinable())m_Thread=std::thread([this]{Run();});m_Wake.notify_one();
            }
            unsigned Wait(){std::unique_lock lock(m_Mutex);m_Idle.wait(lock,[&]{return m_Jobs.empty()&&!m_Busy;});unsigned failures=m_Failures;m_Failures=0;return failures;}
        private:
            struct Job{std::filesystem::path source;TextureColorSpace space;float cutoff;};
            void Run()
            {
                // Keep editing and gameplay responsive: lowest CPU and background I/O priority.
                SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_LOWEST);SetThreadPriority(GetCurrentThread(),THREAD_MODE_BACKGROUND_BEGIN);
                std::unique_lock lock(m_Mutex);
                while(true){
                    m_Wake.wait(lock,[&]{return m_Stop||!m_Jobs.empty();});if(m_Stop)break;
                    Job job=m_Jobs.front();m_Jobs.pop_front();m_Busy=true;lock.unlock();
                    bool failed=false;
                    try{if(!IsFresh(job.source,CompanionPath(job.source,job.space,job.cutoff)))Cook(job.source,job.space,job.cutoff);}
                    catch(const std::exception& e){failed=true;OutputDebugStringA((std::string("E999 texture cook failed: ")+e.what()+"\n").c_str());}
                    lock.lock();m_Busy=false;m_Failures+=failed?1:0;m_Pending.erase(CompanionPath(job.source,job.space,job.cutoff).wstring());
                    if(m_Jobs.empty())m_Idle.notify_all();
                }
                m_Busy=false;m_Idle.notify_all();
            }
            std::mutex m_Mutex;std::condition_variable m_Wake,m_Idle;std::deque<Job> m_Jobs;std::set<std::wstring> m_Pending;
            std::thread m_Thread;bool m_Enabled=false,m_Stop=false,m_Busy=false;unsigned m_Failures=0;
        };
        Worker& Background(){static Worker worker;return worker;}
    }

    std::filesystem::path CompanionPath(const std::filesystem::path& source,TextureColorSpace colorSpace,float alphaCutoff)
    {
        auto path=source;path+=colorSpace==TextureColorSpace::SRGB?L".srgb":L".linear";
        if(alphaCutoff>0)path+=L".a"+std::to_wstring(int(std::lround(alphaCutoff*1000)));
        path+=L".bc7.dds";return path;
    }
    bool IsFresh(const std::filesystem::path& source,const std::filesystem::path& companion)
    {
        std::error_code error;const auto cooked=std::filesystem::last_write_time(companion,error);if(error)return false;
        const auto original=std::filesystem::last_write_time(source,error);return !error&&cooked>=original;
    }
    bool CanCompress(std::uint32_t width,std::uint32_t height){return width>=4&&height>=4&&width%4==0&&height%4==0;}
    bool Cook(const std::filesystem::path& source,TextureColorSpace colorSpace,float alphaCutoff)
    {
        const auto image=ImageData::Load(source);if(!CanCompress(image.width,image.height))return false;
        const auto levels=image.GenerateMipChain(colorSpace,alphaCutoff);
        DirectX::ScratchImage mips;if(FAILED(mips.Initialize2D(SourceFormat(colorSpace),image.width,image.height,1,levels.size())))throw std::runtime_error("Texture cook allocation failed.");
        for(size_t mip=0;mip<levels.size();++mip){const auto* target=mips.GetImage(mip,0,0);const size_t row=size_t(levels[mip].width)*4;
            for(std::uint32_t y=0;y<levels[mip].height;++y)std::memcpy(target->pixels+y*target->rowPitch,levels[mip].pixels.data()+y*row,row);}
        DirectX::ScratchImage compressed;HRESULT result=E_FAIL;
        if(auto device=EncoderDevice())result=DirectX::Compress(device.Get(),mips.GetImages(),mips.GetImageCount(),mips.GetMetadata(),CookedFormat(colorSpace),DirectX::TEX_COMPRESS_DEFAULT,1.f,compressed);
        if(FAILED(result))result=DirectX::Compress(mips.GetImages(),mips.GetImageCount(),mips.GetMetadata(),CookedFormat(colorSpace),DirectX::TEX_COMPRESS_PARALLEL,DirectX::TEX_THRESHOLD_DEFAULT,compressed);
        if(FAILED(result))throw std::runtime_error("BC7 texture compression failed.");
        const auto companion=CompanionPath(source,colorSpace,alphaCutoff);auto temporary=companion;temporary+=L".tmp";
        if(FAILED(DirectX::SaveToDDSFile(compressed.GetImages(),compressed.GetImageCount(),compressed.GetMetadata(),DirectX::DDS_FLAGS_NONE,temporary.c_str())))throw std::runtime_error("Cooked texture write failed.");
        RenameWithRetry(temporary,companion);return true;
    }
    void EnableBackgroundCooking(bool enabled){Background().Enable(enabled);}
    void QueueCook(const std::filesystem::path& source,TextureColorSpace colorSpace,float alphaCutoff){Background().Queue(source,colorSpace,alphaCutoff);}
    unsigned WaitForBackgroundCooks(){return Background().Wait();}
}
