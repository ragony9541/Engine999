#include "Engine/assets/ClusterLod.h"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
static void Need(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
int main(){try{
    constexpr unsigned side=64;std::vector<e999::ClusterLodVertex> vertices;std::vector<std::uint32_t> indices;
    for(unsigned y=0;y<=side;++y)for(unsigned x=0;x<=side;++x){e999::ClusterLodVertex vertex;vertex.position={float(x),.4f*std::sin(x*.2f)*std::cos(y*.2f),float(y)};vertex.attributes={1,1,1,1,0,1,0,float(x)/side,float(y)/side};vertices.push_back(vertex);}
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){unsigned a=y*(side+1)+x,b=a+1,c=a+side+1,d=c+1;indices.insert(indices.end(),{a,c,b,b,c,d});}
    const auto hierarchy=e999::ClusterLod::Build(vertices,indices);
    const auto near=hierarchy.Select({32,2,32},1024,.000001f,.01f),far=hierarchy.Select({32,1000000,32},1024,2,.01f);
    auto triangles=[&](const auto& selected){std::size_t count=0;for(auto i:selected)count+=hierarchy.Clusters().at(i).indices.size()/3;return count;};
    auto area=[&](const auto& selected){double sum=0;for(auto c:selected){const auto& ix=hierarchy.Clusters().at(c).indices;for(std::size_t i=0;i<ix.size();i+=3){const auto& a=vertices.at(ix[i]).position;const auto& b=vertices.at(ix[i+1]).position;const auto& c=vertices.at(ix[i+2]).position;sum+=std::abs(double(b[0]-a[0])*(c[2]-a[2])-double(b[2]-a[2])*(c[0]-a[0]))*.5;}}return sum;};
    Need(triangles(near)==indices.size()/3,"Near LOD lost source detail.");Need(triangles(far)>0&&triangles(far)<triangles(near)/2,"Far LOD did not simplify.");
    Need(std::abs(area(near)-side*side)<.01&&std::abs(area(far)-side*side)<.01,"Hierarchy cut changed terrain coverage.");
    const auto repeat=hierarchy.Select({32,2,32},1024,.000001f,.01f);Need(repeat==near,"LOD camera round trip changed its cut.");
    Need(!hierarchy.Select({0,1e30f,0},1,1,.01f).empty(),"Terminal LOD disappeared at large distance.");
    auto bad=indices;bad[0]=std::uint32_t(vertices.size());bool rejected=false;try{e999::ClusterLod::Build(vertices,bad);}catch(const std::exception&){rejected=true;}Need(rejected,"Invalid cluster index accepted.");
    rejected=false;try{hierarchy.Select({0,0,0},1024,0,.01f);}catch(const std::exception&){rejected=true;}Need(rejected,"Invalid LOD projection accepted.");
    vertices[0].attributes[0]=std::numeric_limits<float>::quiet_NaN();rejected=false;try{e999::ClusterLod::Build(vertices,indices);}catch(const std::exception&){rejected=true;}Need(rejected,"Nonfinite LOD attribute accepted.");
    std::cout<<"Cluster hierarchy groups="<<hierarchy.Groups().size()<<" clusters="<<hierarchy.Clusters().size()<<" near triangles="<<triangles(near)<<" far triangles="<<triangles(far)<<"; cut coverage, camera return and invalid input passed. GPU integration remains pending.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
