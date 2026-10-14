#pragma once
#include "Engine/authoring/AuthoringSession.h"
#include <memory>
namespace e999 {
class PhysicsWorld {
public:
 enum class Backend {Automatic,GpuOnly,CpuOnly};
 PhysicsWorld();~PhysicsWorld();
 PhysicsWorld(const PhysicsWorld&)=delete;PhysicsWorld& operator=(const PhysicsWorld&)=delete;
 void Step(AuthoringSession&,double seconds);void Reset();
 std::array<float,3> ResolveCamera(const std::array<float,3>& target,const std::array<float,3>& eye,float radius,std::uint64_t ignore)const;
 bool Ground(const std::array<float,3>& start,float distance,std::uint64_t ignore,std::array<float,3>& position,std::array<float,3>& normal)const;
 void Character(std::uint64_t,SkeletonPose&,SkeletalRequest&,const DirectX::XMFLOAT4X4& world);
 bool PrepareRecovery(AuthoringSession&,std::uint64_t,SkeletonPose&);
 unsigned ActorCount()const;unsigned StepCount()const;
 bool UsesGpu()const;void SetAdapterLuid(std::uint64_t luid);
 void SetBackend(Backend);
private:struct Impl;std::unique_ptr<Impl> m_Impl;std::uint64_t m_AdapterLuid=0;bool m_HasAdapter=false;Backend m_Backend=Backend::Automatic;
};
}
