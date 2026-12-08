#pragma once
// The GPU device a renderer runs on, without its API (V4 D3D11 plan step 2). Each backend's device derives
// from it; renderer interfaces take it and the backend turns it back into its own device type.
namespace e999
{
    enum class GraphicsBackend { D3D12, D3D11 };

    class GraphicsDevice
    {
    public:
        virtual ~GraphicsDevice() = default;
        virtual GraphicsBackend Backend() const = 0;
    protected:
        GraphicsDevice() = default;
        GraphicsDevice(const GraphicsDevice&) = default;
        GraphicsDevice& operator=(const GraphicsDevice&) = default;
    };
}
