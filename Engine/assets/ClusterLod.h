#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace e999 {
struct ClusterLodVertex {
    std::array<float,3> position{};
    // Color RGBA, normal XYZ, then texture UV; preserved during simplification.
    std::array<float,9> attributes{};
};
class ClusterLod {
public:
    struct Bounds { std::array<float,3> center{};float radius=0,error=0; };
    struct Group { Bounds simplified;std::uint32_t depth=0; };
    struct Cluster { std::uint32_t group=0;std::int32_t refined=-1;Bounds bounds;std::vector<std::uint32_t> indices; };
    static ClusterLod Build(const std::vector<ClusterLodVertex>&,const std::vector<std::uint32_t>&);
    // Camera is in mesh coordinates; projectionScale is half the viewport height
    // times projection[1][1]. Returned clusters form a complete DAG cut.
    std::vector<std::uint32_t> Select(const std::array<float,3>& camera,float projectionScale,float errorPixels,float nearDistance) const;
    const std::vector<Group>& Groups()const{return m_Groups;}
    const std::vector<Cluster>& Clusters()const{return m_Clusters;}
private:
    std::vector<Group> m_Groups;
    std::vector<Cluster> m_Clusters;
};
}
