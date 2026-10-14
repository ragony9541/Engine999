#pragma once
#include "AuthoringSession.h"
#include "Engine/world/Scene.h"
#include <map>
namespace e999 {
class PhysicsWorld;class D3D12Device;class D3D12CommandContext;class Texture;
class AuthoredScene {
public:
 void AdvanceAnimations(AuthoringSession&,double dt,PhysicsWorld* physics=nullptr);
 bool Update(const D3D12Device&,D3D12CommandContext&,const AuthoringSession&,std::shared_ptr<const Mesh> cube,std::shared_ptr<const Mesh> sphere);
 const Scene& Get()const{return m_Scene;}
 std::uint64_t Pick(DirectX::FXMVECTOR origin,DirectX::FXMVECTOR direction)const;
 bool Bounds(std::uint64_t,DirectX::XMFLOAT3& center,float& radius)const;
 bool GizmoAxes(std::uint64_t,std::array<float,9>&)const;
private:
 void Lights(Scene&,const AuthoringSession&);
 struct Binding {std::uint64_t id;Transform local;Material material;};
 std::vector<AuthoringObject> m_Nodes;Scene m_Scene;std::vector<Binding> m_Bindings;
 std::map<std::filesystem::path,Scene> m_Models;
 std::map<std::pair<std::filesystem::path,bool>,std::shared_ptr<const Texture>> m_Textures;
 std::uint64_t m_Structure=0,m_Revision=0,m_Assets=0;
 std::filesystem::path m_Root;
};
}
