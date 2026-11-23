#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>
struct ID3D12Device;
namespace e999 {
// Cloth (P5): position-based (XPBD) cloth on the CPU, in world space, metres and seconds.
// Each particle may be attached to a target (the skinned / animated position of that vertex) with a strength 0..1:
// 1 = follows the target exactly, 0 = free, in between = an elastic tether that pulls back (a stocking hem that can be
// pulled away from the leg and snaps back). Edges resist stretching up to maxStretch (strain limit), opposite vertices of
// neighbouring triangles resist bending. Capsules, spheres and a ground plane push particles out (thickness apart).
// A grab pulls one particle towards a point (mouse / script). With selfDistance > 0, particles that are not neighbours
// in the rest mesh push apart (spatial hash, particle-particle; thin edges can still pass between particles).
struct ClothSettings {
 float stretchCompliance=1e-7f; // m/N, 0 = rigid edges; larger = rubbery
 float maxStretch=1.6f;          // strain limit: an edge never exceeds rest length x this (1..10)
 float bendCompliance=1e-3f;     // larger = softer folds
 float attachCompliance=1e-4f;   // tether softness for strength 0.5 (scaled by (1-s)/s)
 float damping=.02f;             // velocity lost per 1/60 s, 0..1 (air drag)
 float thickness=.008f;          // collision distance in metres
 float friction=.3f;             // 0..1 tangential velocity loss on contact
 float grabCompliance=1e-5f;
 unsigned substeps=8;            // 1..64 per Step
 std::array<float,3> gravity{0,-9.81f,0};
 std::array<float,3> wind{0,0,0}; // m/s; pushes each triangle along its normal by the wind speed relative to the cloth
 bool ground=false;float groundHeight=0;
 float selfDistance=0;           // self-collision: non-neighbouring particles stay this far apart (m), 0 = off
 // Body surface: a particle never sinks more than surfaceDepth (m) behind its target along the target surface normal
 // (clothes stay outside the skin they were modelled on); 0 = off. flipSurface: the triangle winding faces inwards.
 float surfaceDepth=0;bool flipSurface=false;
 // Soft body (closed meshes): with pressure > 0 the enclosed volume is held at pressure x its rest volume (XPBD, compliance
 // volumeCompliance; 0 = stiff). Squeezed, a slime / jelly bulges elsewhere and springs back. Runs on the CPU.
 float pressure=0,volumeCompliance=0;
 float tearStretch=0; // 0 = never tears; else an edge longer than rest x this breaks (CPU)
};
struct ClothCapsule {std::array<float,3> a{},b{};float radius=.05f;};
// Oriented box collider: centre, three unit axes, half extents along them.
struct ClothBox {std::array<float,3> center{};std::array<std::array<float,3>,3> axes{{{1,0,0},{0,1,0},{0,0,1}}};std::array<float,3> half{.5f,.5f,.5f};};
class ClothGpu;
class ClothSolver {
public:
 ClothSolver();~ClothSolver();ClothSolver(ClothSolver&&) noexcept;ClothSolver& operator=(ClothSolver&&) noexcept;
 // GPU solver (ClothGpu): the engine sets its D3D12 device once; SetGpu(true) before Build runs this cloth there when the
 // device and shader are available (otherwise, or after a GPU failure, it stays on the CPU). ContactQuery shapes are not
 // evaluated on the GPU: pass boxes with SetBoxes. OnGpu: this cloth currently runs on the GPU.
 static void SetGpuDevice(ID3D12Device* device);static bool GpuAvailable();
 // Below minimumParticles the CPU is faster (measured: 4096 particles 1.7 ms CPU vs 4 ms GPU; 16384: 7.3 ms vs 3 ms).
 void SetGpu(bool enabled,size_t minimumParticles=8192){m_WantGpu=enabled;m_GpuMinimum=minimumParticles;}bool OnGpu()const{return m_Gpu!=nullptr;}
 // triangles index positions; strength per particle (empty = all free). Throws on invalid input.
 void Build(const std::vector<std::array<float,3>>& positions,const std::vector<std::uint32_t>& triangles,const std::vector<float>& strength={},const ClothSettings& settings={});
 void SetSettings(const ClothSettings& settings);
 const ClothSettings& Settings()const{return m_Settings;}
 // Attachment targets (same count as particles), e.g. the skinned vertex positions this frame.
 void SetTargets(const std::vector<std::array<float,3>>& targets);
 // Colliders for the next steps (capsules include spheres: a == b).
 void SetColliders(std::vector<ClothCapsule> capsules){m_Capsules=std::move(capsules);}
 // Oriented boxes (both solvers; on the CPU they are in addition to ContactQuery).
 void SetBoxes(std::vector<ClothBox> boxes){m_Boxes=std::move(boxes);}
 // Other cloths' particles (world) as spheres of radius: this cloth stays radius + thickness away (cloth on cloth: a skirt
 // over a stocking). Evaluated on the CPU; a GPU cloth given points moves to the CPU.
 void SetPointColliders(std::vector<std::array<float,3>> points,float radius);
 // Tearing: an edge stretched beyond tearStretch x rest length breaks for good (0 = never). TornTriangles: triangle
 // indices (into the Build triangle list) that lost an edge, in order of tearing.
 const std::vector<std::uint32_t>& TornTriangles()const{return m_TornTriangles;}
 // Leaves the GPU (state continues on the CPU at rest).
 void DropGpu();
 // Any other shape (boxes, convex hulls, triangle meshes): given a particle and the collision radius, returns true with
 // the unit push-out direction and depth when it penetrates. Empty = none.
 using ContactQuery=std::function<bool(const std::array<float,3>& point,float radius,std::array<float,3>& normal,float& depth)>;
 void SetContactQuery(ContactQuery query){m_Contact=std::move(query);}
 // Pull one particle towards point; Release lets go. Returns false for an invalid particle.
 bool Grab(std::uint32_t particle,const std::array<float,3>& point);void MoveGrab(const std::array<float,3>& point);void Release();
 bool Grabbing()const{return m_Grab>=0;}
 // Nearest particle within radius of a ray (origin, unit direction); -1 when none.
 int Pick(const std::array<float,3>& origin,const std::array<float,3>& direction,float radius)const;
 // Teleport every particle to its target (or rest pose) with zero velocity.
 void Reset();
 void Step(float seconds);
 const std::vector<std::array<float,3>>& Positions()const{return m_X;}
 // Smooth unit normals of the current targets (zero before the first SetTargets).
 const std::vector<std::array<float,3>>& TargetNormals()const{return m_TargetNormal;}
 const std::vector<std::array<float,3>>& Targets()const{return m_Target;}
 size_t Particles()const{return m_X.size();}
 size_t Edges()const{return m_Stretch.size();}
 // Largest current edge length / rest length (1 = unstretched).
 float MaxStrain()const;
private:
 struct Link {std::uint32_t a,b;float rest;};
 ClothSettings m_Settings;
 std::vector<std::array<float,3>> m_X,m_Previous,m_V,m_Rest,m_Target;std::vector<float> m_Strength,m_InverseMass;
 std::vector<Link> m_Stretch,m_Bend;std::vector<ClothCapsule> m_Capsules;std::vector<std::uint32_t> m_Triangles;std::vector<std::array<float,3>> m_WindAcceleration;ContactQuery m_Contact;std::vector<std::vector<std::uint32_t>> m_Neighbours;std::vector<std::array<float,3>> m_TargetNormal;
 // Self collision grid reused every substep: (cell key, particle) sorted by key then particle.
 std::vector<std::pair<std::uint64_t,std::uint32_t>> m_SelfCells;
 // Point colliders (other cloths' particles) binned once per SetPointColliders; reach < 0 = rebuild.
 std::vector<std::pair<std::uint64_t,std::uint32_t>> m_PointCells;float m_PointCellsReach=-1;std::array<float,3> m_PointMin{},m_PointMax{};
 void SelfCollide();void PreserveVolume(float dt);void CollidePoints();void Tear();float m_RestVolume=0;
 std::vector<std::array<float,3>> m_Points;float m_PointRadius=0;std::vector<std::uint32_t> m_TornTriangles;std::vector<std::vector<std::uint32_t>> m_EdgeTriangles;std::vector<std::pair<std::uint32_t,std::uint32_t>> m_BendEdges;
 int m_Grab=-1;std::array<float,3> m_GrabPoint{};std::vector<ClothBox> m_Boxes;bool m_WantGpu=false;size_t m_GpuMinimum=8192;std::unique_ptr<ClothGpu> m_Gpu;
 void Solve(float dt);
};
}
