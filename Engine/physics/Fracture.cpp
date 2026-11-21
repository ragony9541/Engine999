#include "Fracture.h"
#include <DirectXMath.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <stdexcept>
namespace e999 {
namespace {
using V3=std::array<float,3>;
V3 Sub(const V3& a,const V3& b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
V3 Add(const V3& a,const V3& b){return {a[0]+b[0],a[1]+b[1],a[2]+b[2]};}
V3 Mul(const V3& a,float s){return {a[0]*s,a[1]*s,a[2]*s};}
float Dot(const V3& a,const V3& b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
V3 Cross(const V3& a,const V3& b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
float Length(const V3& a){return std::sqrt(Dot(a,a));}
V3 Normalize(const V3& a){const float l=Length(a);return l>1e-20f?Mul(a,1/l):V3{0,1,0};}
struct Plane{V3 n;float d;}; // inside: n . p + d <= 0
float Side(const Plane& p,const V3& x){return Dot(p.n,x)+p.d;}
Plane Through(const V3& n,const V3& point){return {n,-Dot(n,point)};}
AssetVertex Lerp(const AssetVertex& a,const AssetVertex& b,float t){
 AssetVertex v=t<.5f?a:b;
 for(int k=0;k<3;++k){v.position[k]=a.position[k]+(b.position[k]-a.position[k])*t;v.normal[k]=a.normal[k]+(b.normal[k]-a.normal[k])*t;v.tangent[k]=a.tangent[k]+(b.tangent[k]-a.tangent[k])*t;}
 const V3 n=Normalize({v.normal[0],v.normal[1],v.normal[2]});v.normal={n[0],n[1],n[2]};
 if(a.tangent[3]!=0){const V3 t3=Normalize({v.tangent[0],v.tangent[1],v.tangent[2]});v.tangent={t3[0],t3[1],t3[2],a.tangent[3]};}
 for(int k=0;k<2;++k)v.uv[k]=a.uv[k]+(b.uv[k]-a.uv[k])*t;for(int k=0;k<4;++k)v.color[k]=a.color[k]+(b.color[k]-a.color[k])*t;return v;
}
V3 P(const AssetVertex& v){return {v.position[0],v.position[1],v.position[2]};}
// Sutherland-Hodgman against one plane (keeps the inside).
template<typename T,typename Position,typename Mix> std::vector<T> Clip(const std::vector<T>& polygon,const Plane& plane,Position position,Mix mix){
 std::vector<T> out;if(polygon.empty())return out;out.reserve(polygon.size()+2);
 for(size_t i=0;i<polygon.size();++i){const T& a=polygon[i];const T& b=polygon[(i+1)%polygon.size()];const float sa=Side(plane,position(a)),sb=Side(plane,position(b));
  if(sa<=0)out.push_back(a);if((sa<=0)!=(sb<=0)){const float t=sa/(sa-sb);out.push_back(mix(a,b,t));}}
 return out;
}
std::vector<AssetVertex> ClipVertices(const std::vector<AssetVertex>& p,const Plane& plane){return Clip(p,plane,[](const AssetVertex& v){return P(v);},[](const AssetVertex& a,const AssetVertex& b,float t){return Lerp(a,b,t);});}
std::vector<V3> ClipPoints(const std::vector<V3>& p,const Plane& plane){return Clip(p,plane,[](const V3& v){return v;},[](const V3& a,const V3& b,float t){return Add(a,Mul(Sub(b,a),t));});}
// Outward planes of the convex hull (incremental hull over at most ~1500 points).
std::vector<Plane> HullPlanes(std::vector<V3> points){
 if(points.size()>1500){std::vector<V3> fewer;const size_t step=points.size()/1500+1;for(size_t i=0;i<points.size();i+=step)fewer.push_back(points[i]);points=std::move(fewer);}
 V3 low{1e30f,1e30f,1e30f},high{-1e30f,-1e30f,-1e30f};for(auto& p:points)for(int k=0;k<3;++k){low[k]=std::min(low[k],p[k]);high[k]=std::max(high[k],p[k]);}
 const float scale=std::max(Length(Sub(high,low)),1e-6f),eps=scale*1e-5f;
 // Initial tetrahedron: two far points, the farthest from their line, the farthest from that plane.
 size_t a=0,b=0;for(size_t i=0;i<points.size();++i){if(points[i][0]<points[a][0])a=i;if(points[i][0]>points[b][0])b=i;}
 if(Length(Sub(points[a],points[b]))<eps){for(size_t i=0;i<points.size();++i)if(Length(Sub(points[i],points[a]))>Length(Sub(points[b],points[a])))b=i;}
 size_t c=a;float best=0;for(size_t i=0;i<points.size();++i){const float d=Length(Cross(Sub(points[i],points[a]),Sub(points[b],points[a])));if(d>best){best=d;c=i;}}
 const V3 base=Normalize(Cross(Sub(points[b],points[a]),Sub(points[c],points[a])));size_t d=a;best=0;for(size_t i=0;i<points.size();++i){const float h=std::abs(Dot(Sub(points[i],points[a]),base));if(h>best){best=h;d=i;}}
 auto box=[&]{const V3 m=Mul(Add(low,high),.5f);std::vector<Plane> planes;for(int k=0;k<3;++k){V3 n{0,0,0};n[k]=1;planes.push_back(Through(n,high));n[k]=-1;planes.push_back(Through(n,low));}(void)m;return planes;};
 if(best<eps||c==a||c==b)return box();
 struct Face{size_t v[3];Plane plane;};std::vector<Face> faces;const V3 inside=Mul(Add(Add(points[a],points[b]),Add(points[c],points[d])),.25f);
 auto make=[&](size_t x,size_t y,size_t z){Face f{{x,y,z},{}};V3 n=Normalize(Cross(Sub(points[y],points[x]),Sub(points[z],points[x])));if(Dot(n,Sub(inside,points[x]))>0){std::swap(f.v[1],f.v[2]);n=Mul(n,-1);}f.plane=Through(n,points[x]);return f;};
 faces={make(a,b,c),make(a,b,d),make(a,c,d),make(b,c,d)};
 for(size_t i=0;i<points.size();++i){
  std::vector<char> visible(faces.size(),0);bool any=false;for(size_t f=0;f<faces.size();++f)if(Side(faces[f].plane,points[i])>eps){visible[f]=1;any=true;}if(!any)continue;
  std::map<std::pair<size_t,size_t>,int> edges;for(size_t f=0;f<faces.size();++f)if(visible[f])for(int k=0;k<3;++k)++edges[{faces[f].v[k],faces[f].v[(k+1)%3]}];
  std::vector<Face> next;for(size_t f=0;f<faces.size();++f)if(!visible[f])next.push_back(faces[f]);
  for(auto& [edge,count]:edges)if(!edges.count({edge.second,edge.first})){Face f{{edge.first,edge.second,i},{}};const V3 n=Normalize(Cross(Sub(points[edge.second],points[edge.first]),Sub(points[i],points[edge.first])));f.plane=Through(Dot(n,Sub(inside,points[i]))>0?Mul(n,-1):n,points[i]);next.push_back(f);}
  faces=std::move(next);}
 std::vector<Plane> planes;for(auto& f:faces)planes.push_back({f.plane.n,f.plane.d-eps});return planes;
}
}
std::vector<ModelAsset> FractureModel(const ModelAsset& source,unsigned pieces,unsigned seed){
 using namespace DirectX;
 if(pieces<2||pieces>64)throw std::invalid_argument("Fracture needs 2..64 pieces.");
 // Every part's triangles in model space (the part transforms baked), with its material.
 struct Triangle{AssetVertex v[3];std::uint32_t material;};std::vector<Triangle> triangles;std::vector<V3> points;
 for(const auto& part:source.objects){const auto& mesh=source.meshes.at(part.mesh);const auto world=XMMatrixScaling(part.scale[0],part.scale[1],part.scale[2])*XMMatrixRotationRollPitchYaw(part.rotation[0],part.rotation[1],part.rotation[2])*XMMatrixTranslation(part.position[0],part.position[1],part.position[2]);const auto normalMatrix=XMMatrixTranspose(XMMatrixInverse(nullptr,world));
  std::vector<AssetVertex> baked(mesh.vertices);for(auto& v:baked){XMFLOAT3 p,n,t;XMStoreFloat3(&p,XMVector3TransformCoord(XMVectorSet(v.position[0],v.position[1],v.position[2],1),world));XMStoreFloat3(&n,XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(v.normal[0],v.normal[1],v.normal[2],0),normalMatrix)));XMStoreFloat3(&t,XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(v.tangent[0],v.tangent[1],v.tangent[2],0),world)));
   v.position={p.x,p.y,p.z};v.normal={n.x,n.y,n.z};v.tangent={t.x,t.y,t.z,v.tangent[3]};points.push_back({p.x,p.y,p.z});}
  for(size_t i=0;i+2<mesh.indices.size();i+=3)triangles.push_back({{baked[mesh.indices[i]],baked[mesh.indices[i+1]],baked[mesh.indices[i+2]]},part.material});}
 if(triangles.empty()||points.size()<4)throw std::invalid_argument("Fracture needs a model with triangles.");
 // Winding the model uses for outward faces (compared with its vertex normals), reused for the caps.
 double agree=0;for(auto& t:triangles){const V3 n=Cross(Sub(P(t.v[1]),P(t.v[0])),Sub(P(t.v[2]),P(t.v[0])));agree+=Dot(n,{t.v[0].normal[0]+t.v[1].normal[0]+t.v[2].normal[0],t.v[0].normal[1]+t.v[1].normal[1]+t.v[2].normal[1],t.v[0].normal[2]+t.v[1].normal[2]+t.v[2].normal[2]});}
 const bool crossOutward=agree>=0;
 V3 low{1e30f,1e30f,1e30f},high{-1e30f,-1e30f,-1e30f};for(auto& p:points)for(int k=0;k<3;++k){low[k]=std::min(low[k],p[k]);high[k]=std::max(high[k],p[k]);}
 const V3 centre=Mul(Add(low,high),.5f);const float radius=Length(Sub(high,low))*.5f+1e-4f;
 const auto hull=HullPlanes(points);
 // Seeds: model points pulled part way toward the centre, so cells sit inside the model.
 std::mt19937 random(seed);std::uniform_int_distribution<size_t> pick(0,points.size()-1);std::uniform_real_distribution<float> unit(0,1);std::vector<V3> seeds;
 for(unsigned i=0;i<pieces*8&&seeds.size()<pieces;++i){V3 s=Add(points[pick(random)],Mul(Sub(centre,points[pick(random)]),0));s=Add(s,Mul(Sub(centre,s),.15f+.6f*unit(random)));bool apart=true;for(auto& o:seeds)apart=apart&&Length(Sub(o,s))>radius*.05f;if(apart)seeds.push_back(s);}
 if(seeds.size()<2)throw std::invalid_argument("Fracture could not place its pieces (model too thin).");
 AssetMaterial insideMaterial=source.materials.empty()?AssetMaterial{}:source.materials.front();insideMaterial.name="Inside";
 std::vector<ModelAsset> result;
 for(size_t i=0;i<seeds.size();++i){
  std::vector<Plane> cell;for(size_t j=0;j<seeds.size();++j)if(j!=i){const V3 n=Normalize(Sub(seeds[j],seeds[i]));cell.push_back(Through(n,Mul(Add(seeds[i],seeds[j]),.5f)));}
  std::map<std::uint32_t,AssetMesh> groups;
  auto emit=[&](std::uint32_t material,const std::vector<AssetVertex>& polygon){auto& mesh=groups[material];for(size_t k=1;k+1<polygon.size();++k){const auto base=std::uint32_t(mesh.vertices.size());mesh.vertices.push_back(polygon[0]);mesh.vertices.push_back(polygon[k]);mesh.vertices.push_back(polygon[k+1]);for(std::uint32_t q=0;q<3;++q)mesh.indices.push_back(base+q);}};
  for(const auto& t:triangles){bool out=false;for(const auto& plane:cell){if(Side(plane,P(t.v[0]))>0&&Side(plane,P(t.v[1]))>0&&Side(plane,P(t.v[2]))>0){out=true;break;}}if(out)continue;
   std::vector<AssetVertex> polygon{t.v[0],t.v[1],t.v[2]};for(const auto& plane:cell){polygon=ClipVertices(polygon,plane);if(polygon.size()<3)break;}if(polygon.size()>=3)emit(t.material,polygon);}
  if(groups.empty())continue;
  // Caps: each cell face, kept where it lies inside the hull (and the model's bounds).
  const auto insideIndex=std::uint32_t(source.materials.size());
  for(size_t k=0;k<cell.size();++k){const V3 n=cell[k].n;const V3 u=Normalize(Cross(std::abs(n[1])<.9f?V3{0,1,0}:V3{1,0,0},n)),w=Cross(n,u);const V3 origin=Sub(centre,Mul(n,Side(cell[k],centre)));
   std::vector<V3> face{Add(origin,Add(Mul(u,-2*radius),Mul(w,-2*radius))),Add(origin,Add(Mul(u,2*radius),Mul(w,-2*radius))),Add(origin,Add(Mul(u,2*radius),Mul(w,2*radius))),Add(origin,Add(Mul(u,-2*radius),Mul(w,2*radius)))};
   for(size_t j=0;j<cell.size()&&face.size()>=3;++j)if(j!=k)face=ClipPoints(face,cell[j]);for(const auto& plane:hull){if(face.size()<3)break;face=ClipPoints(face,plane);}if(face.size()<3)continue;
   // Fan order whose cross product points out of the cell (n) in the model's winding convention.
   const V3 cross=Cross(Sub(face[1],face[0]),Sub(face[2],face[0]));if((Dot(cross,n)>=0)!=crossOutward)std::reverse(face.begin(),face.end());
   std::vector<AssetVertex> polygon;for(auto& p:face){AssetVertex v;v.position={p[0],p[1],p[2]};v.normal={n[0],n[1],n[2]};v.tangent={u[0],u[1],u[2],1};v.uv={Dot(p,u),Dot(p,w)};polygon.push_back(v);}emit(insideIndex,polygon);}
  ModelAsset piece;piece.materials=source.materials;piece.materials.push_back(insideMaterial);
  for(auto& [material,mesh]:groups){mesh.name="Piece"+std::to_string(i)+"_"+std::to_string(material);AssetObject object;object.mesh=std::uint32_t(piece.meshes.size());object.material=material;object.name=mesh.name;piece.meshes.push_back(std::move(mesh));piece.objects.push_back(object);}
  result.push_back(std::move(piece));}
 return result;
}
}
