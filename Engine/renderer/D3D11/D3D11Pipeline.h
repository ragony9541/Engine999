#pragma once
// D3D11 raster backend (V4 D3D11 plan step 3): the raster pipeline on feature level 11_0 GPUs. The frame plan
// (LOD, CPU visibility, lights, cascades, constants) is RasterRenderer's, the shaders are the *_5_0 builds of
// Shaders/raster (E999_D3D11 layout: material maps at t24..t35 per draw, decal maps at t36..t67). The passes
// follow D3D12Pipeline: shadow maps, motion / depth prepass, SSAO / GTAO, sky, opaque (+ decals, outlines), SSR,
// glass (sorted or OIT), blended surfaces, fog, rain / snow, TAA, exposure meter, bloom, tone map.
// Object constants go through one ring buffer bound with offsets (D3D11.1 constant buffer offsetting) or, without
// it, a discarded buffer per draw. Depth is read through a read-only depth view, so passes need no depth copy.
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
        // probeGridCapture: a reflection probe grid capture renderer (small shadow maps, objects hidden from probes skipped).
        D3D11Pipeline(const D3D11Device& device, unsigned width, unsigned height, const EnvironmentMap* sharedEnvironment = nullptr, bool probeGridCapture = false);
        GraphicsBackend Backend() const override { return GraphicsBackend::D3D11; }

        // One frame into target (an sRGB render target of the pipeline's size), on the device's immediate context.
        void DrawScene(ID3D11RenderTargetView* target, const Scene& scene, const DirectX::XMFLOAT4X4& unjitteredViewProjection,
            const DirectX::XMFLOAT3& cameraPosition);

        void Resize(unsigned width, unsigned height) override;
        // Reflection probes (D3D11ReflectionProbe.cpp, same rules as D3D12): a static capture filtered on the CPU, or a
        // dynamic probe captured a face per call and GGX-filtered on the GPU (ProbeFilterPS) into two alternating cubes.
        void CaptureReflectionProbe(const GraphicsDevice& device, const Scene& scene, const DirectX::XMFLOAT3& position,
            const DirectX::XMFLOAT3& minimum, const DirectX::XMFLOAT3& maximum, int probeIndex = -1) override;
        void ConfigureDynamicProbe(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& minimum, const DirectX::XMFLOAT3& maximum,
            int probeIndex = -1) override;
        void UpdateDynamicProbe(const GraphicsDevice& device, const Scene& scene, bool asynchronous = false) override;
        void SetLocalReflectionEnabled(bool enabled) override { m_Environment.SetLocalEnabled(enabled); ResetTaaHistory(); }
        bool IsLocalReflectionEnabled() const override { return m_Environment.IsLocalEnabled(); }
        bool IsHdriEnabled() const override { return m_Environment.IsHdriEnabled(); }
        void SetHdriEnabled(bool enabled) override { m_Environment.SetHdriEnabled(enabled); ResetTaaHistory(); }
        void SetEnvironmentImage(const GraphicsDevice& device, const HdrImage* image) override { m_Environment.SetImage(device, image); ResetTaaHistory(); }
        void SetBakedLighting(const GraphicsDevice& device, const BakedLighting* lighting) override;
        void CompleteGpuProfile() override {}
        // Reads the exposure meter of an earlier frame when the GPU has finished it (never waits).
        void CompleteExposure() override;
        bool UsesConstantRing() const { return m_Context1 != nullptr; }
        bool GiActive() const override { return m_GiFrame; }
        bool ScreenGiActive() const override { return m_GiFrame; }

    private:
        template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
        struct Frame;
        struct Target { ComPtr<ID3D11Texture2D> texture; ComPtr<ID3D11RenderTargetView> rtv; ComPtr<ID3D11ShaderResourceView> srv; };
        void CreateTargets();
        void RecordShadows(Frame& f);
        void RecordCamera(Frame& f);
        void RecordPost(Frame& f, ID3D11RenderTargetView* target);
        // Binds the scene inputs every Cube.hlsl pass reads (constants b1..b3, samplers, shadow / environment / baked /
        // decal maps); AO and depth inputs are bound by the passes that have them.
        void BindSceneInputs(Frame& f);
        // One object: visibility, constants (b0), material maps (t24..t35, when materials), streams and indexed draws
        // (visible clusters of large static meshes). mesh: the mesh to draw (a shadow LOD) or null for object.mesh.
        void DrawObject(Frame& f, std::size_t objectIndex, const Mesh* mesh, DirectX::CXMMATRIX viewProjection, bool cameraPass, bool materials);
        void BindObjectConstants(Frame& f, std::size_t objectIndex, DirectX::FXMMATRIX world, DirectX::CXMMATRIX toClip, bool cameraPass);
        void BindMaterial(const SceneObject& object);
        void FullScreen(ID3D11PixelShader* shader, ID3D11VertexShader* vertex = nullptr);
        void CopyHdrToSceneColor();
        void UploadPost(const void* data, std::size_t bytes);
        static Target MakeTarget(ID3D11Device* device, unsigned width, unsigned height, DXGI_FORMAT format);

        ID3D11Device* m_Device;
        ID3D11DeviceContext* m_Context;
        ComPtr<ID3D11DeviceContext1> m_Context1; // set when constant buffer offsets are available
        EnvironmentMap m_Environment;
        ComPtr<ID3D11VertexShader> m_MainVs, m_ShadowVs, m_SkyVs, m_PrepassVs, m_OutlineVs, m_PostVs;
        ComPtr<ID3D11PixelShader> m_MainPs, m_FastPs, m_MainDecalsPs, m_FastDecalsPs, m_ShadowMaskPs, m_SkyPs, m_GlassPs, m_GlassOitPs,
            m_OutlinePs, m_SsrComposePs, m_FogPs, m_FogHalfPs, m_FogComposePs, m_FogReferencePs, m_FogComposeReferencePs,
            m_PrecipitationPs, m_SsaoPs, m_SsaoBlurPs, m_SsaoDebugPs, m_MotionPs, m_PostPs, m_BloomExtractPs, m_BloomBlurPs,
            m_OitComposePs, m_MeterPs, m_TaaPs;
        std::array<std::array<ComPtr<ID3D11PixelShader>, 2>, 2> m_PrepassPs; // [alpha masked][writes motion]
        ComPtr<ID3D11InputLayout> m_MainLayout, m_ShadowLayout, m_PrepassLayout, m_OutlineLayout;
        ComPtr<ID3D11RasterizerState> m_CullBack, m_CullNone, m_CullFront, m_ShadowRaster;
        ComPtr<ID3D11DepthStencilState> m_DepthWrite, m_DepthReuse, m_DepthTest, m_DepthOff;
        ComPtr<ID3D11BlendState> m_FogBlend, m_PrecipitationBlend, m_OitBlend, m_AlphaBlend;
        ComPtr<ID3D11SamplerState> m_ShadowSampler, m_AnisotropicSampler, m_LinearClamp;
        // Object constants: the ring (with offsets) or one discarded buffer per draw size.
        ComPtr<ID3D11Buffer> m_ConstantRing, m_ObjectBuffer, m_SkinnedObjectBuffer;
        unsigned m_RingCursor = 0, m_RingGeneration = 0;
        static constexpr unsigned RingBytes = 8u << 20;
        ComPtr<ID3D11Buffer> m_SkyBuffer, m_LightBuffer, m_DecalBuffer, m_PostBuffer;
        ComPtr<ID3D11Buffer> m_ZeroMorphs; // stride-0 stream for meshes without morph targets
        // Cloth / particle streams of the frame (RasterRenderer::PackDeformedStreams), vertex and index buffer at once.
        // Reflection probes: per-object probe environments (index = SceneObject::reflectionProbe) and the dynamic probe.
        struct DynamicProbe;
        std::shared_ptr<DynamicProbe> m_DynamicProbe;
        std::vector<std::shared_ptr<EnvironmentMap>> m_ObjectProbes;
        const EnvironmentMap* EnvironmentOf(const SceneObject& object) const; // the object's probe or the scene environment
        ComPtr<ID3D11PixelShader> m_ProbeFilterPs;
        // Reflection probe grid (RasterRenderer::UpdateProbeGrid): capture renderer, staging cube and the R11G11B10 cube
        // array the shaders read at t68 (D3D11ReflectionProbe.cpp).
        struct ProbeGrid;
        std::shared_ptr<ProbeGrid> m_ProbeGrid;
        void CaptureProbeGridFace(const GraphicsDevice& device, const Scene& scene, unsigned face, const DirectX::XMFLOAT3& position) override;
        void FilterProbeGrid(unsigned slot) override;
        ID3D11ShaderResourceView* ProbeGridView() const;
        ComPtr<ID3D11Buffer> m_StreamBuffer;
        std::uint64_t m_StreamCapacity = 0;
        void UploadDeformedStreams(const Frame& f);
        ComPtr<ID3D11Texture2D> m_ShadowMap, m_LocalShadowMap;
        std::array<ComPtr<ID3D11DepthStencilView>, 5> m_ShadowDsv;
        std::vector<ComPtr<ID3D11DepthStencilView>> m_LocalShadowDsv;
        ComPtr<ID3D11ShaderResourceView> m_ShadowSrv, m_LocalShadowSrv;
        // Size-dependent targets (CreateTargets).
        Target m_Hdr, m_SceneColor, m_AoGeometry, m_HalfFogTarget, m_Motion;
        std::array<Target, 2> m_Ao, m_TaaHistory, m_Bloom;
        std::array<Target, 3> m_Reflection;               // SSR inputs, made the first frame SSR is on
        Target m_OitAccumulation, m_OitRevealage;         // made the first frame with OIT glass
        ComPtr<ID3D11Texture2D> m_Depth;
        ComPtr<ID3D11DepthStencilView> m_Dsv, m_ReadOnlyDsv;
        ComPtr<ID3D11ShaderResourceView> m_DepthSrv;
        unsigned m_BloomWidth = 1, m_BloomHeight = 1;
        unsigned m_TaaWrite = 0;
        Target m_Meter;
        ComPtr<ID3D11Texture2D> m_MeterReadback;
        bool m_MeterPending = false;
        float m_MeterDeltaTime = 0;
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
        // Screen-space GI (as D3D12 without rays): half-resolution history pair + filtered result (t15..t16), last
        // frame's TAA output (t17), HybridFrame constants (b4). Runs with GTAO and TAA.
        std::array<Target, 3> m_Gi;
        ComPtr<ID3D11PixelShader> m_GiPs, m_GiBlurPs;
        ComPtr<ID3D11Buffer> m_GiBuffer;
        unsigned m_GiCurrent = 0;
        bool m_GiFrame = false, m_GiHistoryValid = false;
        DirectX::XMFLOAT4X4 m_GiPreviousViewProjection{};
        void RecordScreenGi();
    };
}
