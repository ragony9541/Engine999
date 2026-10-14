#include "ClusterLod.h"
#include "meshoptimizer.h"
#define CLUSTERLOD_IMPLEMENTATION
#include "meshopt_clusterlod.h"
#include <cmath>
#include <limits>
#include <stdexcept>

namespace e999 {
namespace {
void Need(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
ClusterLod::Bounds CopyBounds(const clodBounds& source){
    ClusterLod::Bounds result{{source.center[0],source.center[1],source.center[2]},source.radius,source.error};
    for(float v:result.center)Need(std::isfinite(v),"Invalid cluster LOD center.");
    Need(std::isfinite(result.radius)&&result.radius>=0&&std::isfinite(result.error)&&result.error>=0,"Invalid cluster LOD bounds.");
    return result;
}
}
ClusterLod ClusterLod::Build(const std::vector<ClusterLodVertex>& vertices,const std::vector<std::uint32_t>& indices){
    Need(!vertices.empty()&&vertices.size()<=4000000&&!indices.empty()&&indices.size()%3==0&&indices.size()<=24000000,"Invalid cluster LOD mesh size.");
    for(auto index:indices)Need(index<vertices.size(),"Cluster LOD index is outside the vertex buffer.");
    for(const auto& vertex:vertices){for(float v:vertex.position)Need(std::isfinite(v),"Nonfinite cluster LOD position.");for(float v:vertex.attributes)Need(std::isfinite(v),"Nonfinite cluster LOD attribute.");}
    ClusterLod result;
    struct Context { ClusterLod* result;std::size_t indices=0; } context{&result};
    auto output=[](void* data,clodGroup source,const clodCluster* clusters,std::size_t count,std::size_t,unsigned int)->int{
        auto& context=*static_cast<Context*>(data);auto& target=*context.result;
        Need(target.m_Groups.size()<1000000&&source.depth>=0,"Cluster LOD hierarchy exceeds its budget.");
        const auto group=std::uint32_t(target.m_Groups.size());target.m_Groups.push_back({CopyBounds(source.simplified),std::uint32_t(source.depth)});
        for(std::size_t i=0;i<count;++i){const auto& input=clusters[i];
            Need(input.index_count>0&&input.index_count%3==0&&input.index_count<=192&&input.vertex_count<=256,"Invalid cluster LOD cluster size.");
            Need(input.refined>=-1&&(input.refined<0||std::uint32_t(input.refined)<group),"Invalid cluster LOD refinement link.");
            Need(input.index_count<=48000000-context.indices,"Cluster LOD hierarchy index budget exceeded.");context.indices+=input.index_count;
            Cluster cluster;cluster.group=group;cluster.refined=input.refined;cluster.bounds=CopyBounds(input.bounds);cluster.indices.assign(input.indices,input.indices+input.index_count);target.m_Clusters.push_back(std::move(cluster));
        }
        return int(group);
    };
    clodMesh mesh{};mesh.indices=indices.data();mesh.index_count=indices.size();mesh.vertex_count=vertices.size();mesh.vertex_positions=vertices[0].position.data();mesh.vertex_positions_stride=sizeof(ClusterLodVertex);
    constexpr float weights[]={.1f,.1f,.1f,.1f,.5f,.5f,.5f,1.f,1.f};
    mesh.vertex_attributes=vertices[0].attributes.data();mesh.vertex_attributes_stride=sizeof(ClusterLodVertex);mesh.attribute_weights=weights;mesh.attribute_count=9;
    auto config=clodDefaultConfigRT(64);config.optimize_bounds=true;
    const auto total=clodBuild(config,mesh,&context,output,nullptr);
    Need(total==result.m_Clusters.size()&&!result.m_Groups.empty(),"Cluster LOD bake failed.");
    return result;
}
std::vector<std::uint32_t> ClusterLod::Select(const std::array<float,3>& camera,float projectionScale,float errorPixels,float nearDistance)const{
    for(float value:camera)Need(std::isfinite(value),"Invalid cluster LOD camera.");
    Need(std::isfinite(projectionScale)&&projectionScale>0&&std::isfinite(errorPixels)&&errorPixels>0&&std::isfinite(nearDistance)&&nearDistance>0,"Invalid cluster LOD projection.");
    std::vector<bool> refine(m_Groups.size());
    for(std::size_t i=0;i<m_Groups.size();++i){const auto& bounds=m_Groups[i].simplified;double distance2=0;for(unsigned axis=0;axis<3;++axis){double delta=double(camera[axis])-bounds.center[axis];distance2+=delta*delta;}
        const double distance=std::max(double(nearDistance),std::sqrt(distance2)-bounds.radius);
        refine[i]=bounds.error==std::numeric_limits<float>::max()||double(bounds.error)*projectionScale/distance>errorPixels;
    }
    std::vector<std::uint32_t> selected;
    for(std::size_t i=0;i<m_Clusters.size();++i){const auto& cluster=m_Clusters[i];if(refine[cluster.group]&&(cluster.refined<0||!refine[cluster.refined]))selected.push_back(std::uint32_t(i));}
    return selected;
}
}
