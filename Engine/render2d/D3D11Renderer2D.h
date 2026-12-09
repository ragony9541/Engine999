#pragma once
// 2D pipeline on D3D11 (V4): draws a Sprite2DFrame into a render target on the immediate context.
#include "Sprite2D.h"
#include "Engine/renderer/D3D11/D3D11Device.h"
#include <memory>

namespace e999
{
    class GraphicsContext;

    class D3D11Renderer2D
    {
    public:
        D3D11Renderer2D(const D3D11Device& device, GraphicsContext& context);
        ~D3D11Renderer2D();
        // Clears target (width x height) to frame.clear and draws the batches in order.
        void Draw(ID3D11RenderTargetView* target, UINT width, UINT height, const Sprite2DFrame& frame);
        unsigned LastDrawCalls() const { return m_DrawCalls; }

    private:
        template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
        const D3D11Device& m_Device;
        std::shared_ptr<Texture> m_White;
        ComPtr<ID3D11VertexShader> m_Vs;
        ComPtr<ID3D11PixelShader> m_Ps, m_OccluderPs;
        ComPtr<ID3D11BlendState> m_Blend, m_MaxBlend;
        ComPtr<ID3D11RasterizerState> m_Raster;
        ComPtr<ID3D11DepthStencilState> m_Depth;
        ComPtr<ID3D11SamplerState> m_Point, m_Linear;
        ComPtr<ID3D11Buffer> m_Constants, m_Instances;
        ComPtr<ID3D11ShaderResourceView> m_InstanceView;
        ComPtr<ID3D11Buffer> m_Lights;
        ComPtr<ID3D11ShaderResourceView> m_LightView;
        ComPtr<ID3D11Texture2D> m_Occlusion;
        ComPtr<ID3D11RenderTargetView> m_OcclusionTarget;
        ComPtr<ID3D11ShaderResourceView> m_OcclusionView;
        unsigned m_OcclusionSize[2]{};
        std::size_t m_Capacity = 0;
        unsigned m_DrawCalls = 0;
    };
}
