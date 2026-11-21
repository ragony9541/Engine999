#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Cloth.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <vector>
namespace e999 {
// GPU backend of ClothSolver (Shaders/RayTracing/ClothCompute.hlsl, bin/Shaders/ClothCompute.cso): the same XPBD step as
// the CPU solver, on its own compute queue of the engine's D3D12 device. Links are graph-coloured so one dispatch per colour
// updates independent constraints (Gauss-Seidel by colour); self-collision is a Jacobi pass over a hashed grid (8 particles
// per bucket). Step waits for the GPU and reads the positions back (they feed picking, normals and both renderers).
// Boxes are analytic; other shapes (ContactQuery) are not evaluated on the GPU.
class ClothGpu {
public:
 struct LinkData {std::uint32_t a,b;float rest,compliance;};
 static void SetDevice(ID3D12Device* device);
 // A device is set, the shader is present and no GPU step has failed.
 static bool Available();
 ClothGpu(const std::vector<std::array<float,3>>& positions,const std::vector<float>& inverseMass,const std::vector<float>& strength,
  std::vector<LinkData> stretch,std::vector<LinkData> bend,const std::vector<std::uint32_t>& triangles,const std::vector<std::vector<std::uint32_t>>& neighbours);
 ~ClothGpu();
 // Replaces positions (and previous) with these, velocity zero.
 void Teleport(const std::vector<std::array<float,3>>& positions);
 // One frame: substeps of the solver; x receives the result.
 void Step(float seconds,const ClothSettings& settings,const std::vector<std::array<float,3>>& targets,const std::vector<std::array<float,3>>& targetNormals,
  const std::vector<ClothCapsule>& capsules,const std::vector<ClothBox>& boxes,int grab,const std::array<float,3>& grabPoint,std::vector<std::array<float,3>>& x);
 size_t Colours()const{return m_StretchColours.size()+m_BendColours.size();}
private:
 using Buffer=Microsoft::WRL::ComPtr<ID3D12Resource>;
 Buffer Make(size_t bytes,bool upload,bool uav);
 void Write(ID3D12Resource* upload,const void* data,size_t bytes);
 void Run(const std::vector<std::array<float,3>>* teleport,float seconds,const ClothSettings* settings,std::vector<std::array<float,3>>* x);
 Microsoft::WRL::ComPtr<ID3D12Device> m_Device;Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_Queue;Microsoft::WRL::ComPtr<ID3D12CommandAllocator> m_Allocator;
 Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_List;Microsoft::WRL::ComPtr<ID3D12Fence> m_Fence;HANDLE m_Event=nullptr;std::uint64_t m_FenceValue=0;
 size_t m_Particles=0,m_Buckets=1,m_TriangleCount=0;
 Buffer m_X,m_Previous,m_V,m_Temp,m_GridCount,m_GridItems,m_Links,m_NeighbourOffsets,m_Neighbours,m_TriangleOffsets,m_TriangleItems,m_Triangles,m_Colours;
 Buffer m_Target,m_TargetNormal,m_Capsules,m_Boxes,m_Settings,m_Initial,m_Readback;size_t m_CapsuleCapacity=0,m_BoxCapacity=0;
 std::vector<std::pair<std::uint32_t,std::uint32_t>> m_StretchColours,m_BendColours; // first, count in m_Links
};
}
