#pragma once
#include "E999File.h"
#include <DirectXMath.h>
#include <memory>
#include <array>
#include <map>
namespace e999 {
struct CharacterMaterial {unsigned type=0;float scatter=.5f,wetness=.4f,anisotropy=.8f,outline=0,wet=0,detailScale=300,detailStrength=.3f;unsigned detail=0;bool face=false,hair=false;std::array<float,3> skin{.85f,.62f,.52f};std::string faceSdf;
 // Authored detail normal map (tiled detailMapScale times per UV unit, detailMapStrength 0..1) and wrinkle normal map whose weight
 // is wrinkle x the named morph weight (no morph: wrinkle). Project Assets paths, empty = none.
 std::string detailMap,wrinkleMap,wrinkleMorph;float detailMapScale=8,detailMapStrength=.5f,wrinkle=1;}; // faceSdf: toon face shadow threshold map (project Assets path)
struct LimbIK {std::string root,middle,tip;std::array<float,3> target{},pole{0,0,1},normal{0,1,0};float weight=1,sole=.04f,reach=.6f;bool ground=false,plant=true;};
struct SecondaryChain {std::vector<std::string> bones;float stiffness=15,damping=5,radius=.035f;};
struct JointLimit {float twistLow=-.6f,twistHigh=.6f,swing1=.8f,swing2=.8f;};
struct BoneImpulse {std::string bone;std::array<float,3> value{};};
struct SkeletalRequest {std::map<std::string,JointLimit> jointLimits;std::vector<BoneImpulse> impulses;std::map<std::string,CharacterMaterial> materials;std::map<std::string,float> morphs;std::map<std::string,LimbIK> ik;std::map<std::string,SecondaryChain> secondary;std::string blendClip,blendMask;float blendWeight=0;std::string rootMotion;bool ragdoll=false;float ragdollMass=70;
 // Active ragdoll: drive 0..1 = joint motors toward the animated pose (0 = limp), follow 0..1 = each body is pulled toward its
 // animated place (keeps it standing). ragdollBones: only these bones and their children are physical (a limb hit reaction);
 // the rest keeps animating and the character keeps its capsule. Empty = the whole body.
 float ragdollDrive=0,ragdollFollow=0;std::vector<std::string> ragdollBones;std::string clip;bool loop=true;float speed=1,fade=.15f;double seek=-1;std::uint64_t revision=0;};
struct SkeletonPose {
 std::shared_ptr<const ModelAsset> asset;std::array<DirectX::XMFLOAT4X4,256> matrices,normalMatrices; // MaxSkeletonBones (raster Cube.hlsl, RtSkin.hlsl)
 std::map<std::string,float> morphs;std::map<unsigned,std::array<float,MaxMorphTargets>> animatedMorphs;
 float pelvisOffset=0;bool physicalActive=false;std::vector<std::array<float,10>> physicalLocal;std::vector<DirectX::XMFLOAT4X4> globals;std::array<float,3> rootDelta{};std::map<std::string,DirectX::XMFLOAT3> plantedFeet;
 bool initialized=false;std::uint64_t revision=0;int active=-1,previous=-1;double time=0,previousTime=0;float blend=1,fade=.15f,speed=1;bool loop=true,previousLoop=true;float previousSpeed=1;std::vector<std::array<float,10>> currentLocal,interruptedPose;
 explicit SkeletonPose(std::shared_ptr<const ModelAsset> source);void Update(const SkeletalRequest*,double dt);void Rebuild();int Bone(const std::string&)const;void SolveIK(const LimbIK&);void SetGlobals(const std::vector<DirectX::XMFLOAT4X4>&);
};
std::array<float,3> SkinPosition(const AssetVertex&,const SkeletonPose&);
}
