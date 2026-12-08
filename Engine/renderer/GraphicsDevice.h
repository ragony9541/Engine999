#pragma once
// The GPU device a renderer runs on, without its API (V4 D3D11 plan step 2). Each backend's device derives
// from it; renderer interfaces take it and the backend turns it back into its own device type.
#include <cstdint>
#include <string>

namespace e999
{
    enum class GraphicsBackend { D3D12, D3D11 };

    class GraphicsDevice
    {
    public:
        virtual ~GraphicsDevice() = default;
        virtual GraphicsBackend Backend() const = 0;
        // The adapter the device runs on (uma: integrated graphics sharing system memory; luid: DXGI adapter LUID).
        struct AdapterInfo { unsigned vendorId = 0, deviceId = 0; std::uint64_t dedicatedBytes = 0, sharedBytes = 0; bool uma = false; std::string name; std::uint64_t luid = 0; };
        const AdapterInfo& Adapter() const { return m_AdapterInfo; }
        // Local video memory in use and the OS budget; {0, 0} when the adapter cannot report it.
        struct VideoMemory { std::uint64_t usage = 0, budget = 0; };
        virtual VideoMemory QueryVideoMemory() const = 0;
        // True after the GPU device was removed (driver reset, hang); it must be recreated.
        virtual bool IsRemoved() const = 0;
    protected:
        GraphicsDevice() = default;
        GraphicsDevice(const GraphicsDevice&) = default;
        GraphicsDevice& operator=(const GraphicsDevice&) = default;
        AdapterInfo m_AdapterInfo;
    };
}
