#pragma once
// D3D11 raster backend (V4 D3D11 plan step 3c): the core passes of the raster pipeline on feature level 11_0 GPUs.
// The frame plan (LOD, CPU visibility, lights, cascades, constants) is RasterRenderer's, the shaders are the
// *_5_0 builds of Shaders/raster (E999_D3D11 layout: material maps at t24..t35 per draw). Passes so far: sun
// cascades + rain cover + local light shadow maps, sky, opaque (per-draw constants and maps, frustum / cluster
// culling), tone mapping into the caller's target. Prepass / SSAO, motion + TAA, SSR, glass, fog, bloom,
// auto exposure, decals, outlines, precipitation, cloth / particle streams and reflection probes follow (3d).
#include "D3D11Device.h"
#include "Engine/renderer/raster/RasterRenderer.h"
#include "Engine/renderer/resources/EnvironmentMap.h"
#include <array>
#include <cstdint>
#include <vector>

namespace e999
{
    class D3D11Pipeline final : public RasterRenderer
    {
    public:
        D3D11Pipeline(const D3D11Device& device, unsigned width, unsigned height, const EnvironmentMap* sharedEnvironment = nullptr);
        GraphicsBackend Backend() const override { return GraphicsBackend::D3D11; }

        // One frame into target (an sRGB render target of the pipeline's size), on the device's immediate context.
        void DrawScene(ID3D11RenderTargetView* target, const Scene& scene, const DirectX::XMFLOAT4X4& unjitteredViewProjection,
            const DirectX::XMFLOAT3& cameraPosition);

        void Resize(unsigned width, unsigned height) override;
        // Reflection probes are not captured on D3D11 yet (3d): objects use the sky / HDRI environment.
        void CaptureReflectionProbe(const GraphicsDevice&, const Scene&, const DirectX::XMFLOAT3&, const DirectX::XMFLOAT3&,
            const DirectX::XMFLOAT3&, int = -1) override {}
        void ConfigureDynamicProbe(const DirectX::XMFLOAT3&, const DirectX::XMFLOAT3&, const DirectX::XMFLOAT3&, int = -1) override {}
        void UpdateDynamicProbe(const GraphicsDevice&, const Scene&, bool = false) override {}
        void SetLocalReflectionEnabled(bool enabled) override { m_Environment.SetLocalEnabled(enabled); ResetTaaHistory(); }
        bool IsLocalReflectionEnabled() const override { return m_Environment.IsLocalEnabled(); }
        bool IsHdriEnabled() const override { return m_Environment.IsHdriEnabled(); }
        void SetHdriEnabled(bool enabled) override { m_Environment.SetHdriEnabled(enabled); ResetTaaHistory(); }
        void SetEnvironmentImage(const GraphicsDevice& device, const HdrImage* image) override { m_Environment.SetImage(device, image); ResetTaaHistory(); }
        void SetBakedLighting(const GraphicsDevice& device, const BakedLighting* lighting) override;
        void CompleteGpuProfile() override {}
        void CompleteExposure() override {}

    private:
        template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
        struct Frame;
        void CreateTargets();
        void RecordShadows(Frame& f);
        void RecordCamera(Frame& f);
        void RecordPost(Frame& f, ID3D11RenderTargetView* target);
        // One object: visibility, constants (b0), material maps (t24..t35, when materials), streams and indexed draws
        // (visible clusters of large static meshes). mesh: the mesh to draw (a shadow LOD) or null for object.mesh.
        void DrawObject(Frame& f, std::size_t objectIndex, const Mesh* mesh, DirectX::CXMMATRIX viewProjection, bool cameraPass, bool materials);
        void BindMaterial(const SceneObject& object);

        ID3D11Device* m_Device;
        ID3D11DeviceContext* m_Context;
        EnvironmentMap m_Environment;
        ComPtr<ID3D11VertexShader> m_MainVs, m_ShadowVs, m_SkyVs, m_PostVs;
        ComPtr<ID3D11PixelShader> m_MainPs, m_FastPs, m_ShadowMaskPs, m_SkyPs, m_PostPs;
        ComPtr<ID3D11InputLayout> m_MainLayout, m_ShadowLayout;
        ComPtr<ID3D11RasterizerState> m_CullBack, m_CullNone, m_ShadowRaster;
        ComPtr<ID3D11DepthStencilState> m_DepthWrite, m_DepthOff;
        ComPtr<ID3D11SamplerState> m_ShadowSampler, m_AnisotropicSampler, m_LinearClamp;
        ComPtr<ID3D11Buffer> m_ObjectBuffer, m_SkinnedObjectBuffer, m_SkyBuffer, m_LightBuffer, m_DecalBuffer, m_PostBuffer;
        ComPtr<ID3D11Buffer> m_ZeroMorphs; // stride-0 stream for meshes without morph targets
        ComPtr<ID3D11Texture2D> m_ShadowMap, m_LocalShadowMap;
        std::array<ComPtr<ID3D11DepthStencilView>, 5> m_ShadowDsv;
        std::vector<ComPtr<ID3D11DepthStencilView>> m_LocalShadowDsv;
        ComPtr<ID3D11ShaderResourceView> m_ShadowSrv, m_LocalShadowSrv;
        ComPtr<ID3D11Texture2D> m_HdrColor, m_Depth;
        ComPtr<ID3D11RenderTargetView> m_HdrRtv;
        ComPtr<ID3D11ShaderResourceView> m_HdrSrv;
        ComPtr<ID3D11DepthStencilView> m_Dsv;
        std::array<ComPtr<ID3D11ShaderResourceView>, 3> m_Baked;
        // Shadow map caches (same rules as D3D12): a cascade / the rain cover / the local slices are re-rendered only
        // when the casters or their matrices changed.
        std::array<DirectX::XMFLOAT4X4, 4> m_CascadeMatrices{};
        std::array<std::uint64_t, 4> m_CascadeSignature{};
        std::array<bool, 4> m_CascadeCacheValid{};
        DirectX::XMFLOAT4X4 m_RainRendered{};
        std::uint64_t m_RainSignature = 0, m_LocalShadowSignature = 0;
        bool m_RainCacheValid = false;
        unsigned m_PostFrame = 0;
    };
}
