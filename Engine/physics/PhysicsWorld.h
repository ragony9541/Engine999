#pragma once
#include "Engine/authoring/AuthoringSession.h"
#include <memory>
namespace e999 {
class PhysicsWorld {
public:
 // Automatic: GPU dynamics when the scene starts with GpuBodyThreshold+ physics bodies or particle fluids, else CPU.
 // GpuPreferred: GPU whenever CUDA works, CPU fallback (the former Automatic). GpuOnly fails without the GPU.
 enum class Backend {Automatic,GpuOnly,CpuOnly,GpuPreferred};static constexpr long GpuBodyThreshold=500;
 PhysicsWorld();~PhysicsWorld();
 PhysicsWorld(const PhysicsWorld&)=delete;PhysicsWorld& operator=(const PhysicsWorld&)=delete;
 void Step(AuthoringSession&,double seconds);void Reset();
 std::array<float,3> ResolveCamera(const std::array<float,3>& target,const std::array<float,3>& eye,float radius,std::uint64_t ignore)const;
 bool Ground(const std::array<float,3>& start,float distance,std::uint64_t ignore,std::array<float,3>& position,std::array<float,3>& normal)const;
 void Character(std::uint64_t,SkeletonPose&,SkeletalRequest&,const DirectX::XMFLOAT4X4& world);
 bool PrepareRecovery(AuthoringSession&,std::uint64_t,SkeletonPose&);
 // Skinned cloth: the animated skin matrices (and bone positions for bone capsules) of a model node with cloth, each frame.
 void ClothPose(std::uint64_t id,const SkeletonPose& pose);
 struct ClothBones {std::vector<DirectX::XMFLOAT4X4> skin;std::vector<DirectX::XMFLOAT3> joints;};
 unsigned ActorCount()const;unsigned StepCount()const;
 // Contact pairs of the last step, joints, cloth particles (and those solved on the GPU).
 struct Stats {unsigned contacts=0,joints=0,clothParticles=0,clothGpuParticles=0;};Stats Statistics()const;
 bool UsesGpu()const;void SetAdapterLuid(std::uint64_t luid);
 void SetBackend(Backend);
private:struct Impl;std::unique_ptr<Impl> m_Impl;std::map<std::uint64_t,ClothBones> m_ClothPoses;std::uint64_t m_AdapterLuid=0;bool m_HasAdapter=false;Backend m_Backend=Backend::Automatic;
};
}
