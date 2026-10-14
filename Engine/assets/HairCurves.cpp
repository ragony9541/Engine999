#include "HairCurves.h"
#include <cstdint>
#define RTXCR_CURVE_POLYTUBE_ORDER 6
#include "out/deps/RTXCR-Geometry-Library-d6886b9f/include/CurveTessellation.h"
#include <fstream>
#include <stdexcept>
#include <algorithm>
namespace e999 {
std::filesystem::path HairCurveSidecar(const std::filesystem::path& model){auto result=model;result+=L".e999curves";return result;}
HairCurveData ReadHairCurveData(const std::filesystem::path& path){
 HairCurveData data;auto& material=data.material;std::ifstream input{path};std::string magic;unsigned version=0,count=0;material.name="RTXCR hair";material.characterType=3;material.roughness=.3f;material.anisotropy=.8f;
 input>>magic>>version>>count>>material.baseColor[0]>>material.baseColor[1]>>material.baseColor[2]>>material.roughness;
 if(!input||magic!="E999_CURVES"||version!=1||!count||count>100000)throw std::runtime_error("Invalid curve header or segment count (1..100000).");
 for(float color:material.baseColor)if(!std::isfinite(color)||color<0||color>1)throw std::runtime_error("Curve color must be 0..1.");
 if(!std::isfinite(material.roughness)||material.roughness<.045f||material.roughness>1)throw std::runtime_error("Curve roughness must be .045..1.");
 data.endpoints.resize(std::size_t(count)*2);
 for(unsigned segment=0;segment<count;++segment){for(unsigned end=0;end<2;++end){auto& vertex=data.endpoints[segment*2+end];for(auto& component:vertex.position)input>>component;input>>vertex.radius;if(!input)throw std::runtime_error("Truncated curve data.");for(auto value:vertex.position)if(!std::isfinite(value)||std::abs(value)>100000)throw std::runtime_error("Invalid curve position.");if(!std::isfinite(vertex.radius)||vertex.radius<.00001f||vertex.radius>1)throw std::runtime_error("Curve radius must be .00001..1 meters.");}auto a=rtxcr::geometry::math::float3(data.endpoints[segment*2].position.data()),b=rtxcr::geometry::math::float3(data.endpoints[segment*2+1].position.data());if(rtxcr::geometry::math::dot(b-a,b-a)<1e-12f)throw std::runtime_error("Zero length curve segment.");}
 std::string trailing;if(input>>trailing)throw std::runtime_error("Unexpected data after curve segments.");
 return data;
}
ModelAsset LoadHairCurves(const std::filesystem::path& path){
 auto data=ReadHairCurveData(path);const unsigned count=unsigned(data.endpoints.size()/2);auto material=data.material;std::vector<rtxcr::geometry::LineSegment> segments(count);
 for(unsigned i=0;i<count;++i)for(unsigned end=0;end<2;++end){auto& source=data.endpoints[i*2+end];std::copy(source.position.begin(),source.position.end(),segments[i].vertices[end].position);segments[i].vertices[end].radius=source.radius;}
 const size_t vertices=size_t(count)*RTXCR_CURVE_POLYTUBE_ORDER*6;std::vector<float> positions(vertices*3);std::vector<uint32_t> indices(vertices),normals(vertices),tangents(vertices);
 rtxcr::geometry::convertToTrianglePolyTubes(segments,count,indices.data(),positions.data(),normals.data(),tangents.data(),nullptr,nullptr);
 AssetMesh mesh;mesh.name="RTXCR curve tubes";mesh.vertices.resize(vertices);mesh.indices=std::move(indices);
 const std::array<std::array<float,2>,6> uv={{{0,0},{1,1},{0,1},{0,0},{1,0},{1,1}}};
 auto unpack=[](uint32_t packed,unsigned axis){auto byte=int((packed>>(axis*8))&255);return std::max(-1.f,float(byte>=128?byte-256:byte)/127.f);};
 for(size_t i=0;i<vertices;++i){auto& vertex=mesh.vertices[i];for(unsigned axis=0;axis<3;++axis){vertex.position[axis]=positions[i*3+axis];vertex.normal[axis]=unpack(normals[i],axis);vertex.tangent[axis]=unpack(tangents[i],axis);}vertex.uv=uv[i%6];}
 ModelAsset asset;asset.meshes.push_back(std::move(mesh));asset.materials.push_back(material);asset.objects.emplace_back();asset.objects.back().name="Hair strands";return asset;
}
}
