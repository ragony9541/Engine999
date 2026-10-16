#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <vector>
class dtNavMesh;class dtNavMeshQuery;
namespace e999 {
// Agent / voxel settings (metres, degrees). Ranges are checked by Build.
struct NavSettings {float radius=.4f,height=1.8f,climb=.4f,slope=45,cell=.2f;};
// Navigation mesh (B-3) built with Recast 1.6 from world-space triangles and queried with
// Detour. Single tile: the voxel grid may be at most 4096 cells per side (raise cell for
// larger worlds). Walkability uses the triangle slope regardless of winding.
class NavMesh {
public:
 NavMesh();~NavMesh();
 NavMesh(const NavMesh&)=delete;NavMesh& operator=(const NavMesh&)=delete;
 // vertices: x,y,z per vertex; indices: 3 per triangle. Throws on invalid settings, empty
 // input, too large an area for the cell size, or when nothing is walkable.
 void Build(const std::vector<float>& vertices,const std::vector<int>& indices,const NavSettings&);
 bool Ready()const{return m_Query!=nullptr;}
 unsigned Polygons()const{return m_Polygons;}
 // Straight path (corner points, both ends snapped onto the mesh within 2 m horizontally /
 // 4 m vertically). Returns 0 = no path, 1 = complete, 2 = partial (ends at the reachable
 // point closest to the target).
 int FindPath(const std::array<float,3>& from,const std::array<float,3>& to,std::vector<std::array<float,3>>& points)const;
 // Closest point on the mesh; false if none within the search box.
 bool Nearest(const std::array<float,3>& point,std::array<float,3>& result)const;
private:
 void Clear();
 dtNavMesh* m_Mesh=nullptr;dtNavMeshQuery* m_Query=nullptr;unsigned m_Polygons=0;
};
}
