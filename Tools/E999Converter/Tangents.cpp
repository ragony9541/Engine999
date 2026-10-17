// MikkTSpace tangents (C-10) for imported meshes without glTF TANGENT, as the glTF spec asks.
// MikkTSpace (zlib licence, pinned in Tools/FetchGameLibraries.ps1) writes one tangent per
// face corner; corners of a shared vertex that disagree get their own vertex copy.
#include "Tangents.h"
extern "C" {
#include "mikktspace.h"
}
#include <cmath>
namespace e999 {
namespace {
struct Job {std::vector<AssetVertex>* vertices;const std::vector<std::uint32_t>* indices;std::vector<std::array<float,4>> corners;};
Job& Data(const SMikkTSpaceContext* c){return *static_cast<Job*>(c->m_pUserData);}
const AssetVertex& Corner(const SMikkTSpaceContext* c,int face,int vertex){auto& job=Data(c);return (*job.vertices)[(*job.indices)[size_t(face)*3+size_t(vertex)]];}
int Faces(const SMikkTSpaceContext* c){return int(Data(c).indices->size()/3);}
int Corners(const SMikkTSpaceContext*,const int){return 3;}
void Position(const SMikkTSpaceContext* c,float out[],const int f,const int v){const auto& p=Corner(c,f,v).position;out[0]=p[0];out[1]=p[1];out[2]=p[2];}
void Normal(const SMikkTSpaceContext* c,float out[],const int f,const int v){const auto& n=Corner(c,f,v).normal;out[0]=n[0];out[1]=n[1];out[2]=n[2];}
void Uv(const SMikkTSpaceContext* c,float out[],const int f,const int v){const auto& t=Corner(c,f,v).uv;out[0]=t[0];out[1]=t[1];}
void Store(const SMikkTSpaceContext* c,const float t[],const float sign,const int f,const int v){Data(c).corners[size_t(f)*3+size_t(v)]={t[0],t[1],t[2],sign<0?-1.f:1.f};}
bool Same(const std::array<float,4>& a,const std::array<float,4>& b){return a[3]==b[3]&&a[0]*b[0]+a[1]*b[1]+a[2]*b[2]>.9999f;}
}
bool GenerateTangents(std::vector<AssetVertex>& vertices,std::vector<std::uint32_t>& indices){
 if(indices.empty()||indices.size()%3)return false;
 Job job{&vertices,&indices,std::vector<std::array<float,4>>(indices.size(),{0,0,0,0})};
 SMikkTSpaceInterface callbacks{};callbacks.m_getNumFaces=Faces;callbacks.m_getNumVerticesOfFace=Corners;callbacks.m_getPosition=Position;callbacks.m_getNormal=Normal;callbacks.m_getTexCoord=Uv;callbacks.m_setTSpaceBasic=Store;
 SMikkTSpaceContext context{&callbacks,&job};if(!genTangSpaceDefault(&context))return false;
 std::vector<std::vector<std::uint32_t>> copies(vertices.size()); // vertex -> its copies (first = itself)
 std::vector<bool> assigned(vertices.size(),false);
 for(size_t corner=0;corner<indices.size();++corner){
  auto t=job.corners[corner];const float length=std::sqrt(t[0]*t[0]+t[1]*t[1]+t[2]*t[2]);if(!(length>1e-12f)||!std::isfinite(length))t={0,0,0,0};else for(int k=0;k<3;++k)t[k]/=length;
  const std::uint32_t original=indices[corner];
  if(!assigned[original]){assigned[original]=true;vertices[original].tangent=t;copies[original].push_back(original);continue;}
  bool found=false;for(auto copy:copies[original])if(Same(vertices[copy].tangent,t)){indices[corner]=copy;found=true;break;}
  if(!found){AssetVertex v=vertices[original];v.tangent=t;indices[corner]=std::uint32_t(vertices.size());copies[original].push_back(indices[corner]);vertices.push_back(v);}
 }
 return true;
}
}
