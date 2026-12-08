#pragma once
// D3D11 resource context: uploads go through the device (immutable initial data) or the immediate context.
#include "D3D11Device.h"
#include "Engine/renderer/GraphicsContext.h"
#include <stdexcept>

namespace e999
{
    class D3D11Context : public GraphicsContext
    {
    public:
        explicit D3D11Context(const D3D11Device& device) : m_Device(device) {}
        D3D11Context(const D3D11Context&) = delete;
        D3D11Context& operator=(const D3D11Context&) = delete;
        GraphicsBackend Backend() const override { return GraphicsBackend::D3D11; }
        const D3D11Device& Device() const { return m_Device; }
        static D3D11Context& From(GraphicsContext& context)
        {
            if (context.Backend() != GraphicsBackend::D3D11) throw std::invalid_argument("A D3D11 resource was given a context of another graphics API.");
            return static_cast<D3D11Context&>(context);
        }
        // An immutable GPU buffer holding the given bytes (vertex / index / constant data that never changes).
        Microsoft::WRL::ComPtr<ID3D11Buffer> CreateImmutableBuffer(const void* data, UINT bytes, UINT bindFlags) const
        {
            if (!data || !bytes) throw std::invalid_argument("D3D11 buffer needs data.");
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = bytes;
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = bindFlags;
            D3D11_SUBRESOURCE_DATA initial{data, 0, 0};
            Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
            if (FAILED(m_Device.GetDevice()->CreateBuffer(&desc, &initial, buffer.GetAddressOf()))) throw std::runtime_error("D3D11 buffer creation failed.");
            return buffer;
        }
        // Submits the immediate context and waits until the GPU has finished all of it.
        void WaitForGpu() override
        {
            D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT, 0};
            Microsoft::WRL::ComPtr<ID3D11Query> query;
            if (FAILED(m_Device.GetDevice()->CreateQuery(&desc, query.GetAddressOf()))) throw std::runtime_error("D3D11 query creation failed.");
            auto* context = m_Device.GetContext();
            context->End(query.Get());
            context->Flush();
            BOOL done = FALSE;
            while (context->GetData(query.Get(), &done, sizeof(done), 0) == S_FALSE) SwitchToThread();
        }
    private:
        const D3D11Device& m_Device;
    };
}
