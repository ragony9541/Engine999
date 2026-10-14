#include "AssetBounds.h"
#include "Engine/assets/E999File.h"
#include "Engine/assets/Skeleton.h"
#include "Engine/world/Transform.h"
#include <algorithm>
#include <stdexcept>
namespace e999 {
AssetBounds AssetBounds::Load(const std::filesystem::path& file){auto source=std::make_shared<ModelAsset>(E999File::Load(file));const auto& asset=*source;auto pose=asset.bones.empty()?std::shared_ptr<SkeletonPose>{}:std::make_shared<SkeletonPose>(source);std::array<float,3> lo{1e9f,1e9f,1e9f},hi{-1e9f,-1e9f,-1e9f};bool found=false;for(auto& object:asset.objects){Transform transform;transform.position={object.position[0],object.position[1],object.position[2]};transform.rotation={object.rotation[0],object.rotation[1],object.rotation[2]};transform.scale={object.scale[0],object.scale[1],object.scale[2]};auto matrix=transform.GetMatrix();for(auto& vertex:asset.meshes.at(object.mesh).vertices){auto position=pose?SkinPosition(vertex,*pose):vertex.position;DirectX::XMFLOAT3 p;DirectX::XMStoreFloat3(&p,DirectX::XMVector3TransformCoord(DirectX::XMVectorSet(position[0],position[1],position[2],1),DirectX::XMLoadFloat4x4(&matrix)));float v[]={p.x,p.y,p.z};for(int axis=0;axis<3;++axis){lo[axis]=std::min(lo[axis],v[axis]);hi[axis]=std::max(hi[axis],v[axis]);}found=true;}}if(!found)throw std::runtime_error("Model has no geometry.");AssetBounds result;for(int axis=0;axis<3;++axis){result.center[axis]=(lo[axis]+hi[axis])*.5f;result.extent[axis]=std::max(.005f,(hi[axis]-lo[axis])*.5f);}return result;}
}
