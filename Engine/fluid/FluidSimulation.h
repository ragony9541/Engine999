#pragma once
// NVIDIA Flow smoke and fire (Engine999 D3D12 backend, Docs/FlowD3D12.md) driven by the scripts'
// fluid emitters. Flow runs on the engine's device and records its passes into the renderer's
// command list through FluidPass, so simulation and compositing happen inside the frame:
//   1. SetEmitters / SetCellSize / Reset whenever scripts change them,
//   2. the renderer calls Record() from its FluidPass hook (simulate one frame, ray march,
//      composite into the HDR scene colour),
//   3. Submitted() after the frame's command list was executed.
#include "Engine/renderer/FluidPass.h"
#include "Engine/world/Fluids.h"
#include <DirectXMath.h>
#include <map>
#include <memory>
#include <string>
#include <vector>
namespace e999 {
class FluidSimulation {
public:
 // Flow units are centimetres: Flow's defaults (cell size, velocities, ray-march steps) are
 // tuned for them. Engine positions are multiplied by this scale.
 static constexpr float FlowUnitsPerMetre=100.f;
 static constexpr float MinCellSize=.002f,MaxCellSize=.1f; // metres
 // nvflow.dll / nvflowext.dll next to the executable with the D3D12 backend.
 static bool Available(std::string* reason=nullptr);
 FluidSimulation(ID3D12Device* device,ID3D12CommandQueue* queue);
 ~FluidSimulation();
 FluidSimulation(const FluidSimulation&)=delete;FluidSimulation& operator=(const FluidSimulation&)=delete;
 void SetEmitters(const std::map<std::string,FluidEmitterSettings>& emitters);
 // Obstacles of this frame (scene cubes/spheres with physics bodies); at most 256.
 void SetColliders(const std::vector<FluidCollider>& colliders);
 unsigned ColliderCount()const;
 void SetCellSize(float metres);
 float CellSize()const;
 // Fire brightness: Raster composite colour scale, RT emission and fire light (0..10, default 1).
 void SetEmissionScale(float scale);
 float EmissionScale()const;
 void Reset(); // drops all smoke, fire and velocity
 // Camera of this frame (row-vector matrices, as Camera::GetView / GetProjection) and the
 // simulation step (0 while paused: the fluid is still drawn).
 void SetFrame(const DirectX::XMFLOAT4X4& view,const DirectX::XMFLOAT4X4& projection,float deltaTime);
 void Record(ID3D12GraphicsCommandList* list,const FluidPassTarget& target);
 // RT: simulates one frame and resamples Flow's smoke/temperature into VolumeTexture (128^3,
 // R16G16_FLOAT: x smoke, y temperature) and VolumeBounds (4x1 RGBA32F: min+valid, max, fire
 // light centre+radius, fire intensity), both in NON_PIXEL_SHADER_RESOURCE between frames. Used by
 // the path tracer instead of the screen composite.
 static constexpr unsigned VolumeResolution=128;
 void RecordVolume(ID3D12GraphicsCommandList* list);
 ID3D12Resource* VolumeTexture()const;
 ID3D12Resource* VolumeBounds()const;
 void Submitted();      // call after the command list passed to Record()/RecordVolume() was executed
 bool RecordedThisFrame()const;
 unsigned ActiveBlocks()const; // Flow sparse blocks in use (0 = nothing simulated)
 unsigned EmitterCount()const;
private:
 struct Impl;std::unique_ptr<Impl> m;
 static void Release(Impl& impl);
 static unsigned Commit(Impl& impl,bool exportVolume);
 static constexpr float SumScale=1000.f; // fixed point of the fire light sums
};
}
