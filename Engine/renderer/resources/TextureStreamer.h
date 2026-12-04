#pragma once
#include "Material.h"
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace e999
{
    class D3D12Device;
    class D3D12CommandContext;
    class Texture;
    struct TextureData;
    class D3D12UploadQueue;

    // Background texture streaming (A-5/A-6). Decoding (file read, PNG decode + mips, or cooked
    // BC7 load) runs on low-priority worker threads; Pump creates the GPU textures within a
    // time budget and copies them on a dedicated copy queue, so the render thread never waits
    // for the GPU. A texture becomes resident on the first Pump after its copy completes.
    // Callers fill material slots from Find() and patch them when Pump reports arrivals.
    class TextureStreamer
    {
    public:
        explicit TextureStreamer(unsigned workers = 0);
        ~TextureStreamer();
        TextureStreamer(const TextureStreamer&) = delete;
        TextureStreamer& operator=(const TextureStreamer&) = delete;

        std::shared_ptr<const Texture> Find(const TextureRequest& request) const;
        // Queues a decode unless the texture is resident or already queued.
        void Request(const TextureRequest& request);
        // Synchronous load into the resident set (alpha-tested textures feed OMM baking).
        std::shared_ptr<const Texture> Load(const D3D12Device&, D3D12CommandContext&, const TextureRequest& request);
    // Load() for a texture the caller already decoded (parallel model loading): resident copy wins.
    std::shared_ptr<const Texture> Adopt(const TextureRequest& request, std::shared_ptr<const Texture> texture);
        // Uploads decoded textures until the budget is spent. Returns how many became resident.
        // Rethrows the first decode failure (missing/corrupt file) with its path.
        unsigned Pump(const D3D12Device&, D3D12CommandContext&, double budgetMilliseconds = 4.0);
        // Pumps until nothing is queued or decoding (loading screens, export, tests). Every free core
        // helps decode meanwhile; progress(done, total) is called about 30 times a second when given.
        void Flush(const D3D12Device&, D3D12CommandContext&, const std::function<void(std::size_t, std::size_t)>& progress = {});
        // Drops resident textures and abandons queued work (asset root changed).
        void Clear();
        std::size_t Resident() const;
        std::size_t Pending() const;
        // Video-memory pressure: above 85% of the OS budget large textures (>= 1024 texels) arrive
        // without their top mip, above 95% without two (graceful quality loss instead of paging).
        // Sustained > 95%: the largest resident texture is re-streamed one mip smaller every 30 pumps
        // (Apply swaps it into materials); below 70% reduced textures return to full size the same way.
        // Replaced textures stay referenced for 4 more pumps so in-flight frames never read freed memory.
        // Override (tests / settings): ratio >= 0 replaces the measured usage / budget.
        void SetPressureOverride(float ratio) { m_PressureOverride = ratio; }
        // Resident textures currently held below their full size.
        std::size_t Reduced() const;
        std::size_t Downgrades() const { return m_Downgrades; }
        std::size_t Upgrades() const { return m_Upgrades; }
        float Pressure() const { return m_Pressure; }
        // Points every slot with a resident request at the current resident texture (fills arrivals and
        // swaps in re-streamed sizes). Returns true when a slot changed.
        bool Apply(Material& material) const;

    private:
        struct Ready { TextureRequest request; std::shared_ptr<TextureData> data; std::string error; std::uint64_t generation; };
        struct Uploading { TextureRequest request; std::shared_ptr<const Texture> texture; std::uint64_t fence; std::uint64_t generation; };
        void Run();
        // Decodes the front of m_Queue (not empty); lock is held on entry and on return.
        void DecodeOne(std::unique_lock<std::mutex>& lock);
        unsigned Promote();
        void Adjust();
        // Queue a decode even when the request is resident (re-stream at another size). Caller holds m_Mutex.
        bool Requeue(const TextureRequest& request);
        // Declared before m_Upload so the queue (which waits for in-flight copies) dies first.
        std::vector<Uploading> m_Uploading;
        std::unique_ptr<D3D12UploadQueue> m_Upload;
        mutable std::mutex m_Mutex;
        std::condition_variable m_Wake;
        std::deque<TextureRequest> m_Queue;
        std::vector<Ready> m_Ready;
        std::map<TextureRequest, std::shared_ptr<const Texture>> m_Resident;
        std::map<TextureRequest, bool> m_InFlight;
        std::vector<std::thread> m_Workers;
        std::uint64_t m_Generation = 0;
        unsigned m_Decoding = 0;float m_PressureOverride = -1, m_Pressure = 0;
        std::map<TextureRequest, unsigned> m_Drop, m_Dropped;   // requested / applied top-mip drops
        struct Retired { std::shared_ptr<const Texture> texture; unsigned pumps; };
        std::vector<Retired> m_Retired;
        std::uint64_t m_Pumps = 0, m_NextAdjust = 0;std::size_t m_Downgrades = 0, m_Upgrades = 0;
        bool m_Stop = false;
    };
}
