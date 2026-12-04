#include "BakedLighting.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
namespace e999 {
namespace {
constexpr float Y00=.282094792f,Y1=.488602512f;
void Need(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
const DirectX::XMFLOAT3 Forward[6]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
const DirectX::XMFLOAT3 Up[6]={{0,1,0},{0,1,0},{0,0,-1},{0,0,1},{0,1,0},{0,1,0}};
}
void CubeFaceBasis(unsigned face,DirectX::XMFLOAT3& forward,DirectX::XMFLOAT3& up){Need(face<6,"Cube face must be 0..5.");forward=Forward[face];up=Up[face];}
DirectX::XMFLOAT3 CubeTexelDirection(unsigned face,unsigned x,unsigned y,unsigned size){
 const auto f=Forward[face],u=Up[face];const DirectX::XMFLOAT3 r{u.y*f.z-u.z*f.y,u.z*f.x-u.x*f.z,u.x*f.y-u.y*f.x}; // left-handed: right = up x forward
 const float s=(x+.5f)/size*2-1,t=1-(y+.5f)/size*2;DirectX::XMFLOAT3 d{f.x+s*r.x+t*u.x,f.y+s*r.y+t*u.y,f.z+s*r.z+t*u.z};
 const float length=std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z);return {d.x/length,d.y/length,d.z/length};
}
std::array<DirectX::XMFLOAT4,3> ProjectCubeToSh(const std::array<std::vector<DirectX::XMFLOAT3>,6>& faces,unsigned size,float clip){
 Need(size>=1,"Cube size must be positive.");for(auto& face:faces)Need(face.size()==size_t(size)*size,"Cube face size mismatch.");
 double sh[3][4]{};
 for(unsigned face=0;face<6;++face)for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x){
  const float s=(x+.5f)/size*2-1,t=1-(y+.5f)/size*2;const double weight=4.0/(double(size)*size)/std::pow(1+s*s+t*t,1.5);
  auto c=faces[face][size_t(y)*size+x];if(!std::isfinite(c.x)||!std::isfinite(c.y)||!std::isfinite(c.z))continue;
  const float luminance=.2126f*c.x+.7152f*c.y+.0722f*c.z;if(luminance>clip){const float k=clip/luminance;c={c.x*k,c.y*k,c.z*k};}
  const auto d=CubeTexelDirection(face,x,y,size);const double basis[4]={Y00,Y1*d.x,Y1*d.y,Y1*d.z};const double rgb[3]={std::max(0.f,c.x),std::max(0.f,c.y),std::max(0.f,c.z)};
  for(int ch=0;ch<3;++ch)for(int k=0;k<4;++k)sh[ch][k]+=rgb[ch]*basis[k]*weight;}
 std::array<DirectX::XMFLOAT4,3> result;
 // Irradiance / pi = Y00 L00 + 2/3 sum L1m Y1m(n)  (Ramamoorthi & Hanrahan, A0 = pi, A1 = 2pi/3).
 for(int ch=0;ch<3;++ch)result[ch]={float(Y00*sh[ch][0]),float(2.0/3*Y1*sh[ch][1]),float(2.0/3*Y1*sh[ch][2]),float(2.0/3*Y1*sh[ch][3])};
 return result;
}
DirectX::XMFLOAT3 BakedLighting::Probe(unsigned x,unsigned y,unsigned z)const{
 auto axis=[](float lo,float hi,unsigned n,unsigned i){return n<2?(lo+hi)*.5f:lo+(hi-lo)*float(i)/float(n-1);};
 return {axis(minimum.x,maximum.x,nx,x),axis(minimum.y,maximum.y,ny,y),axis(minimum.z,maximum.z,nz,z)};
}
void BakedLighting::Validate()const{
 Need(nx>=1&&ny>=1&&nz>=1&&nx<=MaxProbesPerAxis&&ny<=MaxProbesPerAxis&&nz<=MaxProbesPerAxis,"Baked lighting needs 1..64 probes per axis.");
 Need(red.size()==Count()&&green.size()==Count()&&blue.size()==Count(),"Baked lighting probe data size mismatch.");
 for(float v:{minimum.x,minimum.y,minimum.z,maximum.x,maximum.y,maximum.z})Need(std::isfinite(v)&&std::abs(v)<=1e6f,"Baked lighting bounds must be finite.");
 Need(maximum.x>=minimum.x&&maximum.y>=minimum.y&&maximum.z>=minimum.z,"Baked lighting bounds are inverted.");
 for(auto* channel:{&red,&green,&blue})for(auto& c:*channel)Need(std::isfinite(c.x)&&std::isfinite(c.y)&&std::isfinite(c.z)&&std::isfinite(c.w),"Baked lighting values must be finite.");
}
void BakedLighting::Save(const std::filesystem::path& file)const{
 Validate();std::filesystem::create_directories(file.parent_path());const auto temporary=file.wstring()+L".tmp";
 {std::ofstream out(temporary,std::ios::binary);Need(bool(out),"Cannot write baked lighting.");out.write("E999LIGHT",9);const unsigned version=1;out.write(reinterpret_cast<const char*>(&version),4);
  out.write(reinterpret_cast<const char*>(&minimum),12);out.write(reinterpret_cast<const char*>(&maximum),12);for(unsigned n:{nx,ny,nz})out.write(reinterpret_cast<const char*>(&n),4);
  for(auto* channel:{&red,&green,&blue})out.write(reinterpret_cast<const char*>(channel->data()),std::streamsize(channel->size()*sizeof(DirectX::XMFLOAT4)));Need(bool(out),"Cannot write baked lighting.");}
 std::filesystem::rename(temporary,file);
}
BakedLighting BakedLighting::Load(const std::filesystem::path& file){
 std::ifstream in(file,std::ios::binary);Need(bool(in),"Cannot open baked lighting.");char magic[9]{};unsigned version=0;in.read(magic,9);in.read(reinterpret_cast<char*>(&version),4);
 Need(in&&std::memcmp(magic,"E999LIGHT",9)==0&&version==1,"Not an E999LIGHT version 1 file.");
 BakedLighting result;in.read(reinterpret_cast<char*>(&result.minimum),12);in.read(reinterpret_cast<char*>(&result.maximum),12);for(unsigned* n:{&result.nx,&result.ny,&result.nz})in.read(reinterpret_cast<char*>(n),4);
 Need(in&&result.nx>=1&&result.ny>=1&&result.nz>=1&&result.nx<=MaxProbesPerAxis&&result.ny<=MaxProbesPerAxis&&result.nz<=MaxProbesPerAxis,"Invalid baked lighting grid.");
 for(auto* channel:{&result.red,&result.green,&result.blue}){channel->resize(result.Count());in.read(reinterpret_cast<char*>(channel->data()),std::streamsize(channel->size()*sizeof(DirectX::XMFLOAT4)));}
 Need(bool(in),"Baked lighting file is truncated.");result.Validate();return result;
}
DirectX::XMFLOAT3 BakedLighting::Evaluate(const DirectX::XMFLOAT3& p,const DirectX::XMFLOAT3& n)const{
 auto cell=[](float v,float lo,float hi,unsigned count,unsigned& i,float& f){const float t=count<2||hi<=lo?0:std::clamp((v-lo)/(hi-lo),0.f,1.f)*float(count-1);i=std::min(unsigned(t),count>1?count-2:0);f=count<2?0:t-float(i);};
 unsigned ix,iy,iz;float fx,fy,fz;cell(p.x,minimum.x,maximum.x,nx,ix,fx);cell(p.y,minimum.y,maximum.y,ny,iy,fy);cell(p.z,minimum.z,maximum.z,nz,iz,fz);
 DirectX::XMFLOAT3 result{};
 for(unsigned c=0;c<8;++c){const unsigned x=std::min(ix+(c&1),nx-1),y=std::min(iy+((c>>1)&1),ny-1),z=std::min(iz+((c>>2)&1),nz-1);const float w=((c&1)?fx:1-fx)*(((c>>1)&1)?fy:1-fy)*(((c>>2)&1)?fz:1-fz);
  const size_t k=(size_t(z)*ny+y)*nx+x;auto eval=[&](const DirectX::XMFLOAT4& s){return std::max(0.f,s.x+s.y*n.x+s.z*n.y+s.w*n.z);};
  result.x+=w*eval(red[k]);result.y+=w*eval(green[k]);result.z+=w*eval(blue[k]);}
 return result;
}
unsigned RepairBuriedProbes(BakedLighting& l){
 const size_t count=l.Count();if(count<2)return 0;auto index=[&](int x,int y,int z){return size_t(x)+size_t(l.nx)*(size_t(y)+size_t(l.ny)*size_t(z));};
 auto luminance=[&](size_t i){return .2126f*l.red[i].x+.7152f*l.green[i].x+.0722f*l.blue[i].x;};
 std::vector<char> valid(count,1);unsigned buried=0;
 std::vector<float> around;around.reserve(26);
 for(int z=0;z<int(l.nz);++z)for(int y=0;y<int(l.ny);++y)for(int x=0;x<int(l.nx);++x){float brightest=0;around.clear();
  for(int dz=-1;dz<=1;++dz)for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){const int px=x+dx,py=y+dy,pz=z+dz;if((!dx&&!dy&&!dz)||px<0||py<0||pz<0||px>=int(l.nx)||py>=int(l.ny)||pz>=int(l.nz))continue;const float v=luminance(index(px,py,pz));brightest=std::max(brightest,v);around.push_back(v);}
  // Buried: far below the brightest neighbour, or far below the typical (median) neighbour. A probe inside a
  // machine in a lit hall sees only back faces (~0.01 against 0.12 around it: 8% of the brightest, so the
  // brightest test alone kept it and the floor under it went dark); next to a lamp the median stays low.
  float median=0;if(!around.empty()){std::nth_element(around.begin(),around.begin()+around.size()/2,around.end());median=around[around.size()/2];}
  const float self=luminance(index(x,y,z));
  if((brightest>0&&self<brightest*.03f)||(median>0&&self<median*.15f)){valid[index(x,y,z)]=0;++buried;}}
 for(unsigned pass=0;pass<8;++pass){bool changed=false;auto next=valid;
  for(int z=0;z<int(l.nz);++z)for(int y=0;y<int(l.ny);++y)for(int x=0;x<int(l.nx);++x){const size_t i=index(x,y,z);if(valid[i])continue;DirectX::XMFLOAT4 r{},g{},b{};float weight=0;
   for(int dz=-1;dz<=1;++dz)for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){const int px=x+dx,py=y+dy,pz=z+dz;if(px<0||py<0||pz<0||px>=int(l.nx)||py>=int(l.ny)||pz>=int(l.nz))continue;const size_t j=index(px,py,pz);if(!valid[j])continue;
    const float w=1.f/float(std::abs(dx)+std::abs(dy)+std::abs(dz));auto add=[&](DirectX::XMFLOAT4& to,const DirectX::XMFLOAT4& v){to.x+=v.x*w;to.y+=v.y*w;to.z+=v.z*w;to.w+=v.w*w;};add(r,l.red[j]);add(g,l.green[j]);add(b,l.blue[j]);weight+=w;}
   if(weight>0){auto scale=[&](DirectX::XMFLOAT4 v){return DirectX::XMFLOAT4{v.x/weight,v.y/weight,v.z/weight,v.w/weight};};l.red[i]=scale(r);l.green[i]=scale(g);l.blue[i]=scale(b);next[i]=1;changed=true;}}
  valid=std::move(next);if(!changed)break;}
 return buried;}
bool BakeCoversScene(const BakedLighting& l,DirectX::XMFLOAT3 lo,DirectX::XMFLOAT3 hi){
 const float sceneLo[3]={lo.x,lo.y,lo.z},sceneHi[3]={hi.x,hi.y,hi.z},gridLo[3]={l.minimum.x,l.minimum.y,l.minimum.z},gridHi[3]={l.maximum.x,l.maximum.y,l.maximum.z};const unsigned cells[3]={l.nx,l.ny,l.nz};
 for(int a=0;a<3;++a){const float cell=(gridHi[a]-gridLo[a])/float(std::max(cells[a],2u)-1),margin=std::max(cell*1.25f,.5f);
  if(sceneLo[a]<gridLo[a]-margin||sceneHi[a]>gridHi[a]+margin)return false;}
 return true;}
BakedLighting BakedLightingGrid(DirectX::XMFLOAT3 minimum,DirectX::XMFLOAT3 maximum,float spacing,unsigned maxProbes){
 return BakedLightingGrid(minimum,maximum,DirectX::XMFLOAT3{spacing,spacing,spacing},maxProbes);
}
BakedLighting BakedLightingGrid(DirectX::XMFLOAT3 minimum,DirectX::XMFLOAT3 maximum,DirectX::XMFLOAT3 spacing,unsigned maxProbes){
 Need(std::isfinite(spacing.x)&&std::isfinite(spacing.y)&&std::isfinite(spacing.z)&&spacing.x>0&&spacing.y>0&&spacing.z>0&&maxProbes>=8,"Baked lighting spacing must be positive.");
 BakedLighting grid;grid.minimum=minimum;grid.maximum=maximum;
 auto count=[&](float extent,float step){return std::clamp(unsigned(std::ceil(std::max(0.f,extent)/step))+1,2u,BakedLighting::MaxProbesPerAxis);};
 for(;;){grid.nx=count(maximum.x-minimum.x,spacing.x);grid.ny=count(maximum.y-minimum.y,spacing.y);grid.nz=count(maximum.z-minimum.z,spacing.z);if(grid.Count()<=maxProbes)break;spacing.x*=1.15f;spacing.y*=1.15f;spacing.z*=1.15f;}
 grid.red.assign(grid.Count(),{});grid.green=grid.red;grid.blue=grid.red;return grid;
}
DirectX::XMFLOAT3 BakeAxisSpacing(DirectX::XMFLOAT3 minimum,DirectX::XMFLOAT3 maximum,float spacing){
 // A thin axis (a 3 m room height, a narrow corridor) gets at least MinCells probe cells across it, so
 // floor, mid-height and ceiling light are told apart; never finer than 0.25 m nor coarser than `spacing`.
 constexpr float MinCells=4;
 auto axis=[&](float extent){return std::clamp(std::max(0.f,extent)/MinCells,std::min(.25f,spacing),spacing);};
 return {axis(maximum.x-minimum.x),axis(maximum.y-minimum.y),axis(maximum.z-minimum.z)};
}
}
