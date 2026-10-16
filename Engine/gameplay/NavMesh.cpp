// Recast / Detour 1.6.0 (zlib licence, pinned in Tools/FetchGameLibraries.ps1): the standard
// single-tile pipeline (voxelize, filter, erode by agent radius, watershed regions, contours,
// polygons + detail mesh) and a Detour query for paths.
#include "NavMesh.h"
#include "Recast.h"
#include "DetourNavMesh.h"
#include "DetourNavMeshBuilder.h"
#include "DetourNavMeshQuery.h"
#include "DetourCommon.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
namespace e999 {
namespace {
void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error("Navmesh: "+message);}
template<class T,void(*Free)(T*)> struct Owned {T* p=nullptr;~Owned(){if(p)Free(p);}T* operator->()const{return p;}T& operator*()const{return *p;}};
constexpr unsigned short WalkFlag=1;
}
NavMesh::NavMesh()=default;
NavMesh::~NavMesh(){Clear();}
void NavMesh::Clear(){if(m_Query)dtFreeNavMeshQuery(m_Query);if(m_Mesh)dtFreeNavMesh(m_Mesh);m_Query=nullptr;m_Mesh=nullptr;m_Polygons=0;}
void NavMesh::Build(const std::vector<float>& vertices,const std::vector<int>& indices,const NavSettings& s){
 Need(std::isfinite(s.radius)&&s.radius>=0&&s.radius<=10,"radius must be 0..10 m");Need(std::isfinite(s.height)&&s.height>=.1f&&s.height<=20,"height must be 0.1..20 m");
 Need(std::isfinite(s.climb)&&s.climb>=0&&s.climb<=5,"climb must be 0..5 m");Need(std::isfinite(s.slope)&&s.slope>=0&&s.slope<=89,"slope must be 0..89 degrees");
 Need(std::isfinite(s.cell)&&s.cell>=.05f&&s.cell<=4,"cell must be 0.05..4 m");
 Need(!vertices.empty()&&vertices.size()%3==0&&!indices.empty()&&indices.size()%3==0,"no static collision triangles to build from");
 const int vertexCount=int(vertices.size()/3),triangleCount=int(indices.size()/3);Need(vertices.size()<=3ull*8000000&&indices.size()<=3ull*8000000,"at most 8M triangles");
 for(float v:vertices)Need(std::isfinite(v),"non-finite vertex");for(int i:indices)Need(i>=0&&i<vertexCount,"index out of range");
 rcConfig c{};c.cs=s.cell;c.ch=std::max(.05f,s.cell*.5f);c.walkableSlopeAngle=s.slope;
 c.walkableHeight=std::max(3,int(std::ceil(s.height/c.ch)));c.walkableClimb=int(std::floor(s.climb/c.ch));c.walkableRadius=int(std::ceil(s.radius/c.cs));
 c.maxEdgeLen=int(12/c.cs);c.maxSimplificationError=1.3f;c.minRegionArea=8*8;c.mergeRegionArea=20*20;c.maxVertsPerPoly=6;c.detailSampleDist=c.cs*6;c.detailSampleMaxError=c.ch;
 rcCalcBounds(vertices.data(),vertexCount,c.bmin,c.bmax);c.bmax[1]+=c.ch*4;rcCalcGridSize(c.bmin,c.bmax,c.cs,&c.width,&c.height);
 Need(c.width>0&&c.height>0&&c.width<=4096&&c.height<=4096,"area is "+std::to_string(c.width)+" x "+std::to_string(c.height)+" cells; raise cell so each side is at most 4096");
 // Walkable by slope on either winding (one-sided colliders and imported meshes differ).
 const float limit=std::cos(s.slope*3.14159265f/180);std::vector<unsigned char> areas(size_t(triangleCount),RC_NULL_AREA);
 for(int t=0;t<triangleCount;++t){const float* a=&vertices[size_t(indices[t*3])*3];const float* b=&vertices[size_t(indices[t*3+1])*3];const float* d=&vertices[size_t(indices[t*3+2])*3];
  const float e0[3]={b[0]-a[0],b[1]-a[1],b[2]-a[2]},e1[3]={d[0]-a[0],d[1]-a[1],d[2]-a[2]};const float n[3]={e0[1]*e1[2]-e0[2]*e1[1],e0[2]*e1[0]-e0[0]*e1[2],e0[0]*e1[1]-e0[1]*e1[0]};
  const float length=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);if(length>0&&std::abs(n[1])/length>limit)areas[size_t(t)]=RC_WALKABLE_AREA;}
 rcContext context(false);
 Owned<rcHeightfield,rcFreeHeightField> solid{rcAllocHeightfield()};Need(solid.p&&rcCreateHeightfield(&context,*solid,c.width,c.height,c.bmin,c.bmax,c.cs,c.ch),"out of memory (heightfield)");
 Need(rcRasterizeTriangles(&context,vertices.data(),vertexCount,indices.data(),areas.data(),triangleCount,*solid,c.walkableClimb),"rasterization failed");
 rcFilterLowHangingWalkableObstacles(&context,c.walkableClimb,*solid);rcFilterLedgeSpans(&context,c.walkableHeight,c.walkableClimb,*solid);rcFilterWalkableLowHeightSpans(&context,c.walkableHeight,*solid);
 Owned<rcCompactHeightfield,rcFreeCompactHeightfield> compact{rcAllocCompactHeightfield()};Need(compact.p&&rcBuildCompactHeightfield(&context,c.walkableHeight,c.walkableClimb,*solid,*compact),"compact heightfield failed");
 Need(rcErodeWalkableArea(&context,c.walkableRadius,*compact),"erosion failed");
 Need(rcBuildDistanceField(&context,*compact)&&rcBuildRegions(&context,*compact,0,c.minRegionArea,c.mergeRegionArea),"region building failed");
 Owned<rcContourSet,rcFreeContourSet> contours{rcAllocContourSet()};Need(contours.p&&rcBuildContours(&context,*compact,c.maxSimplificationError,c.maxEdgeLen,*contours),"contour building failed");
 Owned<rcPolyMesh,rcFreePolyMesh> polygons{rcAllocPolyMesh()};Need(polygons.p&&rcBuildPolyMesh(&context,*contours,c.maxVertsPerPoly,*polygons),"polygon mesh failed");
 Owned<rcPolyMeshDetail,rcFreePolyMeshDetail> detail{rcAllocPolyMeshDetail()};Need(detail.p&&rcBuildPolyMeshDetail(&context,*polygons,*compact,c.detailSampleDist,c.detailSampleMaxError,*detail),"detail mesh failed");
 Need(polygons->npolys>0,"nothing is walkable (check slope / agent height / radius)");Need(polygons->nverts<0xffff,"too many navmesh vertices; raise cell");
 for(int i=0;i<polygons->npolys;++i)polygons->flags[i]=polygons->areas[i]==RC_WALKABLE_AREA?WalkFlag:0;
 dtNavMeshCreateParams p{};p.verts=polygons->verts;p.vertCount=polygons->nverts;p.polys=polygons->polys;p.polyAreas=polygons->areas;p.polyFlags=polygons->flags;p.polyCount=polygons->npolys;p.nvp=polygons->nvp;
 p.detailMeshes=detail->meshes;p.detailVerts=detail->verts;p.detailVertsCount=detail->nverts;p.detailTris=detail->tris;p.detailTriCount=detail->ntris;
 p.walkableHeight=s.height;p.walkableRadius=s.radius;p.walkableClimb=s.climb;rcVcopy(p.bmin,polygons->bmin);rcVcopy(p.bmax,polygons->bmax);p.cs=c.cs;p.ch=c.ch;p.buildBvTree=true;
 unsigned char* data=nullptr;int size=0;Need(dtCreateNavMeshData(&p,&data,&size),"Detour data creation failed");
 dtNavMesh* mesh=dtAllocNavMesh();if(!mesh||dtStatusFailed(mesh->init(data,size,DT_TILE_FREE_DATA))){if(mesh)dtFreeNavMesh(mesh);else dtFree(data);Need(false,"Detour init failed");}
 dtNavMeshQuery* query=dtAllocNavMeshQuery();if(!query||dtStatusFailed(query->init(mesh,4096))){if(query)dtFreeNavMeshQuery(query);dtFreeNavMesh(mesh);Need(false,"Detour query init failed");}
 Clear();m_Mesh=mesh;m_Query=query;m_Polygons=unsigned(polygons->npolys);
}
bool NavMesh::Nearest(const std::array<float,3>& point,std::array<float,3>& result)const{
 if(!m_Query)return false;dtQueryFilter filter;filter.setIncludeFlags(WalkFlag);const float extents[3]={2,4,2};dtPolyRef ref=0;
 return dtStatusSucceed(m_Query->findNearestPoly(point.data(),extents,&filter,&ref,result.data()))&&ref;
}
int NavMesh::FindPath(const std::array<float,3>& from,const std::array<float,3>& to,std::vector<std::array<float,3>>& points)const{
 points.clear();if(!m_Query)return 0;dtQueryFilter filter;filter.setIncludeFlags(WalkFlag);const float extents[3]={2,4,2};
 dtPolyRef start=0,end=0;float a[3],b[3];
 if(dtStatusFailed(m_Query->findNearestPoly(from.data(),extents,&filter,&start,a))||!start||dtStatusFailed(m_Query->findNearestPoly(to.data(),extents,&filter,&end,b))||!end)return 0;
 constexpr int Max=512;dtPolyRef corridor[Max];int count=0;
 if(dtStatusFailed(m_Query->findPath(start,end,a,b,&filter,corridor,&count,Max))||count<=0)return 0;
 const bool complete=corridor[count-1]==end;if(!complete){float closest[3];if(dtStatusSucceed(m_Query->closestPointOnPoly(corridor[count-1],b,closest,nullptr)))dtVcopy(b,closest);}
 float straight[Max*3];unsigned char flags[Max];dtPolyRef refs[Max];int corners=0;
 if(dtStatusFailed(m_Query->findStraightPath(a,b,corridor,count,straight,flags,refs,&corners,Max))||corners<=0)return 0;
 for(int i=0;i<corners;++i)points.push_back({straight[i*3],straight[i*3+1],straight[i*3+2]});
 return complete?1:2;
}
}
