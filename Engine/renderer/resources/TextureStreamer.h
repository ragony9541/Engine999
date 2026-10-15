#pragma once
#include "Material.h"
#include <condition_variable>
#include <deque>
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

    // Background texture streaming (A-5). Decoding (file read, PNG decode + mips, or cooked
    // BC7 load) runs on low-priority worker threads; Pump uploads finished textures on the
    // render thread within a time budget. Callers fill material slots from Find() and patch
    // them when Pump reports arrivals.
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
        // Uploads decoded textures until the budget is spent. Returns how many became resident.
        // Rethrows the first decode failure (missing/corrupt file) with its path.
        unsigned Pump(const D3D12Device&, D3D12CommandContext&, double budgetMilliseconds = 4.0);
        // Pumps until nothing is queued or decoding (loading screens, export, tests).
        void Flush(const D3D12Device&, D3D12CommandContext&);
        // Drops resident textures and abandons queued work (asset root changed).
        void Clear();
        std::size_t Resident() const;
        std::size_t Pending() const;
        // Fills every empty slot whose request is resident. Returns true when a slot changed.
        bool Apply(Material& material) const;

    private:
        struct Ready { TextureRequest request; std::shared_ptr<TextureData> data; std::string error; std::uint64_t generation; };
        void Run();
        mutable std::mutex m_Mutex;
        std::condition_variable m_Wake;
        std::deque<TextureRequest> m_Queue;
        std::vector<Ready> m_Ready;
        std::map<TextureRequest, std::shared_ptr<const Texture>> m_Resident;
        std::map<TextureRequest, bool> m_InFlight;
        std::vector<std::thread> m_Workers;
        std::uint64_t m_Generation = 0;
        unsigned m_Decoding = 0;
        bool m_Stop = false;
    };
}
