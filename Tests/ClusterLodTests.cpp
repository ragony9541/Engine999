#include "Engine/assets/ClusterLod.h"
#include "Engine/assets/AutoLod.h"
#include <cmath>
#include <cstddef>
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
    // Automatic raster LODs (index lists over the same vertices, borders locked).
    struct AutoVertex{float position[3],normal[3],uv[2];};
    const auto grid=[&](bool wavy,unsigned n,std::vector<AutoVertex>& points,std::vector<std::uint32_t>& gridIndices){
        points.clear();gridIndices.clear();
        for(unsigned y=0;y<=n;++y)for(unsigned x=0;x<=n;++x)points.push_back({{float(x),wavy?.4f*std::sin(x*.2f)*std::cos(y*.2f):0.f,float(y)},{0,1,0},{float(x)/n,float(y)/n}});
        for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x){unsigned a=y*(n+1)+x,b=a+1,c=a+n+1,d=c+1;gridIndices.insert(gridIndices.end(),{a,c,b,b,c,d});}};
    const auto lods=[&](const std::vector<AutoVertex>& points,const std::vector<std::uint32_t>& gridIndices){
        return e999::BuildAutoLods(points.data(),points.size(),sizeof(AutoVertex),offsetof(AutoVertex,position),offsetof(AutoVertex,normal),gridIndices);};
    const auto planarArea=[](const std::vector<AutoVertex>& points,const std::vector<std::uint32_t>& ix){double sum=0;for(std::size_t i=0;i<ix.size();i+=3){const auto& a=points.at(ix[i]).position;const auto& b=points.at(ix[i+1]).position;const auto& c=points.at(ix[i+2]).position;sum+=std::abs(double(b[0]-a[0])*(c[2]-a[2])-double(b[2]-a[2])*(c[0]-a[0]))*.5;}return sum;};
    std::vector<AutoVertex> points;std::vector<std::uint32_t> gridIndices;
    grid(true,side,points,gridIndices);
    const auto wavy=lods(points,gridIndices);
    Need(!wavy.empty(),"Auto LOD did not simplify a dense wavy grid.");
    std::size_t previous=gridIndices.size();float previousDiameter=std::numeric_limits<float>::infinity();
    for(const auto& level:wavy){
        Need(level.indices.size()%3==0&&level.indices.size()*4<=previous*3,"Auto LOD level saved too little.");
        Need(level.maximumPixelDiameter>0&&level.maximumPixelDiameter<previousDiameter,"Auto LOD thresholds must fall strictly.");
        for(auto index:level.indices)Need(index<points.size(),"Auto LOD index out of range.");
        Need(std::abs(planarArea(points,level.indices)-side*side)<.01,"Auto LOD moved the locked border.");
        previous=level.indices.size();previousDiameter=level.maximumPixelDiameter;}
    grid(false,side,points,gridIndices);
    const auto flat=lods(points,gridIndices);
    Need(!flat.empty()&&flat[0].maximumPixelDiameter>1000,"A flat grid should simplify at almost no error.");
    grid(true,8,points,gridIndices);
    Need(lods(points,gridIndices).empty(),"Meshes under AutoLodMinimumTriangles must keep one level.");
    std::cout<<"Auto LOD levels "<<wavy.size()<<" (first "<<wavy[0].indices.size()/3<<" gridIndices, up to "<<wavy[0].maximumPixelDiameter<<" px); ";
    std::cout<<"Cluster hierarchy groups="<<hierarchy.Groups().size()<<" clusters="<<hierarchy.Clusters().size()<<" near triangles="<<triangles(near)<<" far triangles="<<triangles(far)<<"; cut coverage, camera return and invalid input passed. GPU integration remains pending.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
