#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Engine/renderer/scene/Atmosphere.h"
#include "Engine/renderer/scene/BakedLighting.h"
#include "Engine/renderer/resources/HdrImage.h"
#include "Engine/world/Scene.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <array>
#include <memory>
#include <vector>
#include <string>
namespace e999 {
class D3D12Device;class D3D12CommandContext;class D3D12RtRenderer;
// Bakes BakedLighting for the raster "high" preset: the RT path tracer renders a small cube map at
// every probe (accumulated over several frames, GI bounces on, denoiser off) and each capture is
// projected to order-1 SH. Step() works within a time budget so the editor stays responsive.
// Needs DXR 1.1 (the bake runs on the developer's machine; players only load the result).
class D3D12LightBaker {
public:
 struct Settings {
  float spacing=2;unsigned maxProbes=2048,faceSize=16,frames=24,bounces=3;float clip=64;
  AtmosphereSettings sky;std::shared_ptr<const HdrImage> hdri;float hdriIntensity=1,hdriRotation=0;
 };
 D3D12LightBaker(const D3D12Device& device,D3D12CommandContext& context,const Scene& scene,const Settings& settings);
 ~D3D12LightBaker();
 // Renders faces until about budgetMilliseconds have passed; true once every probe is baked.
 bool Step(D3D12CommandContext& context,double budgetMilliseconds);
 float Progress()const;bool Done()const{return m_Next>=m_Lighting.Count()*6;}
 const BakedLighting& Result()const{return m_Lighting;}
 // Probes found inside geometry and filled from their neighbours (RepairBuriedProbes).
 unsigned BuriedProbes()const{return m_Buried;}
 // Scene bounds used for the probe grid (objects' world AABBs, slightly expanded).
 static void SceneBounds(const Scene& scene,DirectX::XMFLOAT3& minimum,DirectX::XMFLOAT3& maximum);
private:
 const D3D12Device& m_Device;Scene m_Scene;/* copy: editing may rebuild the live scene during a bake */Settings m_Settings;std::unique_ptr<D3D12RtRenderer> m_Renderer;
 Microsoft::WRL::ComPtr<ID3D12Resource> m_Target,m_Readback;BakedLighting m_Lighting;size_t m_Next=0;
 std::array<std::vector<DirectX::XMFLOAT3>,6> m_Faces;
 void ReadFace(D3D12CommandContext& context,std::vector<DirectX::XMFLOAT3>& face);
 unsigned m_Buried=0;
};
}
