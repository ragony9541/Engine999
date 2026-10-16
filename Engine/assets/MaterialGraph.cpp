#include "Engine/assets/MaterialGraph.h"
#include "Engine/renderer/resources/ImageData.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <functional>
#include <iomanip>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
namespace e999 {
namespace {
using F4=std::array<float,4>;
constexpr float Pi=3.14159265358979f;
[[noreturn]] void Fail(const std::string& message){throw std::runtime_error("Material graph: "+message);}
const std::vector<MaterialGraphType>& Table(){
 static const std::vector<MaterialGraphType> types{
  {"uv",{},{{"scale","1,1"},{"offset","0,0"},{"rotation","0"}},"Pixel UV x scale, rotated (degrees) about 0.5, + offset."},
  {"value",{},{{"value","0.5"}},"Constant grey (alpha 1)."},
  {"color",{},{{"color","1,1,1,1"}},"Constant linear RGBA."},
  {"texture",{{"uv",{0,0,0,0},true}},{{"path",""},{"srgb","1"}},"Project image (Assets/...), bilinear and repeating. srgb 1 decodes colour to linear."},
  {"noise",{{"uv",{0,0,0,0},true}},{{"scale","8"},{"octaves","4"},{"gain","0.5"},{"seed","0"}},"Tileable gradient fBm noise in 0..1 (integer scale tiles across the UV square)."},
  {"voronoi",{{"uv",{0,0,0,0},true}},{{"scale","8"},{"seed","0"}},"Tileable cells: x distance to the nearest point, y cell random, z distance to the cell edge."},
  {"checker",{{"uv",{0,0,0,0},true}},{{"scale","8"}},"0 / 1 checker."},
  {"gradient",{{"uv",{0,0,0,0},true}},{{"axis","0"}},"Repeating 0..1 ramp along U (axis 0) or V (axis 1)."},
  {"bricks",{{"uv",{0,0,0,0},true}},{{"rows","8"},{"columns","4"},{"mortar","0.05"},{"bevel","0.05"},{"seed","0"}},"Running bond: x brick mask (0 mortar, bevelled to 1), y per-brick random, z edge distance."},
  {"add",{{"a",{0,0,0,0},false},{"b",{0,0,0,0},false}},{},"a + b"},
  {"subtract",{{"a",{0,0,0,0},false},{"b",{0,0,0,0},false}},{},"a - b"},
  {"multiply",{{"a",{1,1,1,1},false},{"b",{1,1,1,1},false}},{},"a x b"},
  {"lerp",{{"a",{0,0,0,1},false},{"b",{1,1,1,1},false},{"t",{.5f,.5f,.5f,.5f},false}},{},"a..b by t.x"},
  {"power",{{"a",{0,0,0,1},false}},{{"exponent","2.2"}},"RGB raised to exponent (negative values become 0)."},
  {"invert",{{"a",{0,0,0,1},false}},{},"1 - RGB (alpha kept)."},
  {"clamp",{{"a",{0,0,0,1},false}},{{"min","0"},{"max","1"}},"Clamp all components."},
  {"remap",{{"a",{0,0,0,1},false}},{{"from","0,1"},{"to","0,1"}},"Linear map of RGB from one range to another (clamped)."},
  {"channel",{{"a",{0,0,0,1},false}},{{"index","0"}},"Broadcast one component (0 R, 1 G, 2 B, 3 A) to RGB."},
  {"normal",{{"height",{0,0,0,1},false}},{{"strength","1"}},"Tangent-space normal from height.x slopes, packed 0..1 (strength 1: full height over 1/50 of the UV square tilts 45 degrees)."},
  {"output",{{"albedo",{0,0,0,0},false},{"normal",{0,0,0,0},false},{"roughness",{0,0,0,0},false},{"metallic",{0,0,0,0},false},{"emissive",{0,0,0,0},false},{"occlusion",{0,0,0,0},false},{"height",{0,0,0,0},false}},{{"emissive_strength","1"}},"Material slots. Unconnected slots are not baked; emissive_strength scales the emission map."},
 };
 return types;
}
std::vector<float> Numbers(const std::string& text,const std::string& name){
 std::vector<float> values;std::stringstream in(text);std::string part;
 while(std::getline(in,part,',')){char* end=nullptr;const float v=std::strtof(part.c_str(),&end);if(part.empty()||end!=part.c_str()+part.size()||!std::isfinite(v))Fail("invalid number '"+text+"' for "+name);values.push_back(v);}
 return values;
}
bool AssetReference(const std::string& path){
 auto p=std::filesystem::u8path(path);if(path.empty()||path.find_first_of("\\:\r\n\"")!=std::string::npos||p.is_absolute()||p.has_root_path()||*p.begin()!=L"Assets")return false;
 for(auto& part:p)if(part==L".."||part==L"."||part.empty())return false;return true;
}
std::uint32_t Id(const std::string& text){if(text.empty()||text.size()>9||!std::all_of(text.begin(),text.end(),[](char c){return c>='0'&&c<='9';}))Fail("invalid node link '"+text+"'");return std::uint32_t(std::stoul(text));}
// Accepted parameter range (count of components is that of the default).
void Range(const std::string& type,const std::string& name,const std::vector<float>& v){
 auto all=[&](float lo,float hi){for(float x:v)if(x<lo||x>hi)Fail(type+"."+name+" must be "+std::to_string(lo)+".."+std::to_string(hi));};
 if(name=="scale")all(type=="uv"?-4096.f:.0001f,4096);else if(name=="offset")all(-4096,4096);else if(name=="rotation")all(-36000,36000);
 else if(name=="octaves")all(1,8);else if(name=="gain")all(0,1);else if(name=="seed")all(0,1e6f);else if(name=="srgb")all(0,1);else if(name=="axis")all(0,1);
 else if(name=="rows"||name=="columns")all(1,256);else if(name=="mortar")all(0,.5f);else if(name=="bevel")all(0,.5f);else if(name=="exponent")all(.01f,64);
 else if(name=="index")all(0,3);else if(name=="strength")all(0,32);else if(name=="emissive_strength")all(0,1000);else all(-1e6f,1e6f);
 if((name=="octaves"||name=="srgb"||name=="axis"||name=="rows"||name=="columns"||name=="index"||name=="seed")&&std::any_of(v.begin(),v.end(),[](float x){return x!=std::floor(x);}))Fail(type+"."+name+" must be an integer");
}
std::uint32_t Hash(std::uint32_t x,std::uint32_t y,std::uint32_t seed){std::uint32_t h=x*0x8da6b343u^y*0xd8163841u^seed*0xcb1ab31fu^0x9e3779b9u;h^=h>>16;h*=0x7feb352du;h^=h>>15;h*=0x846ca68bu;h^=h>>16;return h;}
float Random(std::uint32_t h){return float(h&0xffffffu)/16777216.f;}
int Wrap(int i,int period){i%=period;return i<0?i+period:i;}
float Fade(float t){return t*t*t*(t*(t*6-15)+10);}
// Periodic gradient noise, about -0.7..0.7.
float Gradient(float x,float y,int period,std::uint32_t seed){
 const float fx=std::floor(x),fy=std::floor(y);const int x0=int(fx),y0=int(fy);const float dx=x-fx,dy=y-fy;
 auto corner=[&](int i,int j,float ox,float oy){const float a=Random(Hash(std::uint32_t(Wrap(x0+i,period)),std::uint32_t(Wrap(y0+j,period)),seed))*2*Pi;return std::cos(a)*ox+std::sin(a)*oy;};
 const float u=Fade(dx),v=Fade(dy);
 const float a=corner(0,0,dx,dy),b=corner(1,0,dx-1,dy),c=corner(0,1,dx,dy-1),d=corner(1,1,dx-1,dy-1);
 return (a+(b-a)*u)+((c+(d-c)*u)-(a+(b-a)*u))*v;
}
float SrgbToLinear(float c){return c<=.04045f?c/12.92f:std::pow((c+.055f)/1.055f,2.4f);}
std::uint8_t LinearToSrgb8(float c){c=std::clamp(std::isfinite(c)?c:0.f,0.f,1.f);c=c<=.0031308f?c*12.92f:1.055f*std::pow(c,1/2.4f)-.055f;return std::uint8_t(std::lround(c*255));}
std::uint8_t Unorm8(float c){return std::uint8_t(std::lround(std::clamp(std::isfinite(c)?c:0.f,0.f,1.f)*255));}
float Fract(float x){return x-std::floor(x);}

struct Compiled {
 const MaterialGraphType* type=nullptr;std::vector<int> inputs;std::vector<std::vector<float>> parameters;const ImageData* image=nullptr;std::uint32_t id=0;
 float P(size_t i,size_t c=0)const{return parameters[i][c];}
};
class Evaluator {
public:
 Evaluator(const MaterialGraph& graph,const std::filesystem::path& root,float texel):m_Texel(texel){
  graph.Validate();std::map<std::uint32_t,int> index;for(size_t i=0;i<graph.nodes.size();++i)index[graph.nodes[i].id]=int(i);
  for(auto& node:graph.nodes){Compiled c;c.id=node.id;c.type=MaterialGraph::Type(node.type);
   for(auto& input:c.type->inputs){auto found=node.values.find(input.name);c.inputs.push_back(found==node.values.end()?-1:index.at(Id(found->second)));}
   for(auto& parameter:c.type->parameters){auto found=node.values.find(parameter.name);const std::string text=found==node.values.end()?parameter.defaults:found->second;
    const bool path=std::string(parameter.name)=="path";c.parameters.push_back(path?std::vector<float>{}:Numbers(text,parameter.name));
    if(path&&!text.empty()){auto& image=m_Images[text];if(!image){image=std::make_unique<ImageData>(ImageData::Load(root/std::filesystem::u8path(text)));if(!image->width||!image->height||image->pixels.size()<size_t(image->width)*image->height*4)Fail("could not read "+text);}c.image=image.get();}}
   m_Nodes.push_back(std::move(c));}
  for(int i=0;i<256;++i)m_Linear[i]=SrgbToLinear(i/255.f);
 }
 int Index(std::uint32_t id)const{for(size_t i=0;i<m_Nodes.size();++i)if(m_Nodes[i].id==id)return int(i);return -1;}
 size_t Count()const{return m_Nodes.size();}
 const Compiled& At(int i)const{return m_Nodes[size_t(i)];}
 // memo / stamp: per-thread cache for the base UV of this pixel (null for offset evaluations).
 F4 Eval(int n,float u,float v,F4* memo,std::uint32_t* stamps,std::uint32_t stamp)const{
  if(memo&&stamps[n]==stamp)return memo[n];
  const F4 r=Compute(m_Nodes[size_t(n)],u,v,memo,stamps,stamp);
  if(memo){memo[n]=r;stamps[n]=stamp;}return r;
 }
private:
 F4 In(const Compiled& c,size_t i,float u,float v,F4* memo,std::uint32_t* stamps,std::uint32_t stamp)const{
  if(c.inputs[i]>=0)return Eval(c.inputs[i],u,v,memo,stamps,stamp);
  const auto& input=c.type->inputs[i];if(input.baseUv)return {u,v,0,1};return {input.defaults[0],input.defaults[1],input.defaults[2],input.defaults[3]};
 }
 F4 Sample(const ImageData& image,float u,float v,bool srgb)const{
  const float x=Fract(u)*image.width-.5f,y=Fract(v)*image.height-.5f;const float fx=std::floor(x),fy=std::floor(y);const float tx=x-fx,ty=y-fy;
  auto texel=[&](int i,int j){const size_t o=(size_t(Wrap(int(fy)+j,int(image.height)))*image.width+size_t(Wrap(int(fx)+i,int(image.width))))*4;F4 c;for(int k=0;k<4;++k){const auto b=image.pixels[o+k];c[k]=srgb&&k<3?m_Linear[b]:b/255.f;}return c;};
  const F4 a=texel(0,0),b=texel(1,0),c=texel(0,1),d=texel(1,1);F4 r;for(int k=0;k<4;++k){const float top=a[k]+(b[k]-a[k])*tx,bottom=c[k]+(d[k]-c[k])*tx;r[k]=top+(bottom-top)*ty;}return r;
 }
 F4 Compute(const Compiled& c,float u,float v,F4* memo,std::uint32_t* stamps,std::uint32_t stamp)const{
  const std::string& t=c.type->name;auto in=[&](size_t i){return In(c,i,u,v,memo,stamps,stamp);};
  auto grey=[](float x){return F4{x,x,x,1};};
  if(t=="uv"){const float a=c.P(2)*Pi/180,s=std::sin(a),k=std::cos(a);const float x=u-.5f,y=v-.5f;return {(x*k-y*s+.5f)*c.P(0,0)+c.P(1,0),(x*s+y*k+.5f)*c.P(0,1)+c.P(1,1),0,1};}
  if(t=="value")return grey(c.P(0));
  if(t=="color")return {c.P(0,0),c.P(0,1),c.P(0,2),c.P(0,3)};
  if(t=="texture"){const F4 p=in(0);return c.image?Sample(*c.image,p[0],p[1],c.P(1)!=0):F4{1,0,1,1};}
  if(t=="noise"){const F4 p=in(0);const int base=std::max(1,int(std::lround(c.P(0))));const int octaves=int(c.P(1));const float gain=c.P(2);const auto seed=std::uint32_t(c.P(3));
   float sum=0,amplitude=1,total=0;int period=base;for(int o=0;o<octaves;++o){sum+=amplitude*Gradient(p[0]*period,p[1]*period,period,seed+std::uint32_t(o)*1013u);total+=amplitude;amplitude*=gain;period*=2;}
   return grey(std::clamp(.5f+.75f*sum/std::max(total,1e-6f),0.f,1.f));}
  if(t=="voronoi"){const F4 p=in(0);const int period=std::max(1,int(std::lround(c.P(0))));const auto seed=std::uint32_t(c.P(1));const float x=p[0]*period,y=p[1]*period;const int cx=int(std::floor(x)),cy=int(std::floor(y));
   float f1=1e9f,f2=1e9f;std::uint32_t cell=0;
   for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i){const auto h=Hash(std::uint32_t(Wrap(cx+i,period)),std::uint32_t(Wrap(cy+j,period)),seed);const float px=cx+i+Random(h),py=cy+j+Random(Hash(h,7u,seed));const float d=std::hypot(px-x,py-y);if(d<f1){f2=f1;f1=d;cell=h;}else if(d<f2)f2=d;}
   return {std::min(f1,1.f),Random(Hash(cell,13u,seed)),std::min((f2-f1)*.5f,1.f),1};}
  if(t=="checker"){const F4 p=in(0);const float s=c.P(0);return grey(float((int(std::floor(p[0]*s))+int(std::floor(p[1]*s)))&1));}
  if(t=="gradient"){const F4 p=in(0);return grey(Fract(p[int(c.P(0))]));}
  if(t=="bricks"){const F4 p=in(0);const int rows=int(c.P(0)),columns=int(c.P(1));const float mortar=c.P(2),bevel=c.P(3);const auto seed=std::uint32_t(c.P(4));
   const float y=Fract(p[1])*rows;const int row=std::min(int(std::floor(y)),rows-1);const float x=Fract(p[0])*columns+((row&1)?.5f:0.f);const int column=int(std::floor(x));const float fx=x-std::floor(x),fy=y-row;
   // Edge distance in units of the brick height.
   const float edge=std::min(std::min(fx,1-fx)*rows/float(columns),std::min(fy,1-fy));
   const float mask=bevel>0?std::clamp((edge-mortar*.5f)/bevel,0.f,1.f):(edge>=mortar*.5f?1.f:0.f);
   return {mask,Random(Hash(std::uint32_t(Wrap(column,columns)),std::uint32_t(row),seed)),std::min(edge*2,1.f),1};}
  if(t=="add"){const F4 a=in(0),b=in(1);return {a[0]+b[0],a[1]+b[1],a[2]+b[2],a[3]+b[3]};}
  if(t=="subtract"){const F4 a=in(0),b=in(1);return {a[0]-b[0],a[1]-b[1],a[2]-b[2],a[3]-b[3]};}
  if(t=="multiply"){const F4 a=in(0),b=in(1);return {a[0]*b[0],a[1]*b[1],a[2]*b[2],a[3]*b[3]};}
  if(t=="lerp"){const F4 a=in(0),b=in(1);const float w=in(2)[0];F4 r;for(int k=0;k<4;++k)r[k]=a[k]+(b[k]-a[k])*w;return r;}
  if(t=="power"){F4 a=in(0);for(int k=0;k<3;++k)a[k]=std::pow(std::max(a[k],0.f),c.P(0));return a;}
  if(t=="invert"){F4 a=in(0);for(int k=0;k<3;++k)a[k]=1-a[k];return a;}
  if(t=="clamp"){F4 a=in(0);for(float& x:a)x=std::clamp(x,c.P(0),std::max(c.P(0),c.P(1)));return a;}
  if(t=="remap"){F4 a=in(0);const float lo=c.P(0,0),hi=c.P(0,1),to0=c.P(1,0),to1=c.P(1,1);for(int k=0;k<3;++k){const float w=hi!=lo?std::clamp((a[k]-lo)/(hi-lo),0.f,1.f):0.f;a[k]=to0+(to1-to0)*w;}return a;}
  if(t=="channel"){const F4 a=in(0);const float x=a[size_t(c.P(0))];return {x,x,x,1};}
  if(t=="normal"){const float d=m_Texel;auto h=[&](float x,float y){return c.inputs[0]>=0?Eval(c.inputs[0],x,y,nullptr,nullptr,0)[0]:0.f;};
   const float k=c.P(0)*.02f;const float sx=(h(u+d,v)-h(u-d,v))/(2*d)*k,sy=(h(u,v+d)-h(u,v-d))/(2*d)*k;const float l=std::sqrt(sx*sx+sy*sy+1);
   return {.5f-.5f*sx/l,.5f-.5f*sy/l,.5f+.5f/l,1};}
  return {0,0,0,1};// output: not evaluated directly
 }
 std::vector<Compiled> m_Nodes;std::map<std::string,std::unique_ptr<ImageData>> m_Images;float m_Linear[256]{};float m_Texel;
};
}

const std::vector<MaterialGraphType>& MaterialGraph::Types(){return Table();}
const MaterialGraphType* MaterialGraph::Type(const std::string& name){for(auto& t:Table())if(name==t.name)return &t;return nullptr;}
const MaterialGraphNode* MaterialGraph::Node(std::uint32_t id)const{for(auto& n:nodes)if(n.id==id)return &n;return nullptr;}
MaterialGraphNode* MaterialGraph::Node(std::uint32_t id){for(auto& n:nodes)if(n.id==id)return &n;return nullptr;}
const MaterialGraphNode* MaterialGraph::Output()const{for(auto& n:nodes)if(n.type=="output")return &n;return nullptr;}
std::uint32_t MaterialGraph::NextId()const{std::uint32_t id=1;for(auto& n:nodes)id=std::max(id,n.id+1);return id;}
bool MaterialGraph::operator==(const MaterialGraph& o)const{if(size!=o.size||nodes.size()!=o.nodes.size())return false;for(size_t i=0;i<nodes.size();++i){auto& a=nodes[i];auto& b=o.nodes[i];if(a.id!=b.id||a.type!=b.type||a.x!=b.x||a.y!=b.y||a.values!=b.values)return false;}return true;}
std::vector<std::string> MaterialGraph::TexturePaths()const{std::vector<std::string> paths;for(auto& n:nodes)if(n.type=="texture"){auto f=n.values.find("path");if(f!=n.values.end()&&!f->second.empty()&&std::find(paths.begin(),paths.end(),f->second)==paths.end())paths.push_back(f->second);}return paths;}

void MaterialGraph::Validate()const{
 if(size<MinSize||size>MaxSize)Fail("size must be "+std::to_string(MinSize)+".."+std::to_string(MaxSize));
 if(nodes.size()>MaxNodes)Fail("at most "+std::to_string(MaxNodes)+" nodes");
 std::set<std::uint32_t> ids;unsigned outputs=0;
 for(auto& n:nodes){if(!n.id||!ids.insert(n.id).second)Fail("duplicate or zero node id "+std::to_string(n.id));if(!std::isfinite(n.x)||!std::isfinite(n.y)||std::abs(n.x)>1e6f||std::abs(n.y)>1e6f)Fail("invalid node position");}
 std::map<std::uint32_t,std::vector<std::uint32_t>> links;
 for(auto& n:nodes){const auto* type=Type(n.type);if(!type)Fail("unknown node type '"+n.type+"'");outputs+=n.type=="output";
  for(auto& [key,value]:n.values){
   const auto input=std::find_if(type->inputs.begin(),type->inputs.end(),[&](auto& i){return key==i.name;});
   if(input!=type->inputs.end()){const auto target=Id(value);if(!ids.count(target))Fail("node "+std::to_string(n.id)+" links missing node "+value);if(target==n.id)Fail("node "+std::to_string(n.id)+" links itself");if(Node(target)->type=="output")Fail("the output node has no value to link");links[n.id].push_back(target);continue;}
   const auto parameter=std::find_if(type->parameters.begin(),type->parameters.end(),[&](auto& p){return key==p.name;});
   if(parameter==type->parameters.end())Fail("node "+std::to_string(n.id)+" ("+n.type+") has no '"+key+"'");
   if(key=="path"){if(!value.empty()&&!AssetReference(value))Fail("texture path must be a project path under Assets/: "+value);continue;}
   const auto numbers=Numbers(value,key);if(numbers.size()!=Numbers(parameter->defaults,key).size())Fail(n.type+"."+key+" needs "+std::to_string(Numbers(parameter->defaults,key).size())+" values");Range(n.type,key,numbers);}
 }
 if(outputs>1)Fail("only one output node");
 // Cycles: depth-first search over input links.
 std::map<std::uint32_t,int> state;std::function<void(std::uint32_t)> visit=[&](std::uint32_t id){auto& s=state[id];if(s==2)return;if(s==1)Fail("links form a cycle through node "+std::to_string(id));s=1;for(auto next:links[id])visit(next);s=2;};
 for(auto& n:nodes)visit(n.id);
}

MaterialGraph MaterialGraph::Parse(const std::string& text){
 std::istringstream in(text);std::string line;MaterialGraph graph;graph.nodes.clear();bool header=false;unsigned number=0;
 while(std::getline(in,line)){++number;if(!line.empty()&&line.back()=='\r')line.pop_back();const auto first=line.find_first_not_of(" \t");if(first==std::string::npos||line[first]=='#')continue;
  std::istringstream words(line);std::string keyword;words>>keyword;
  if(!header){std::uint32_t version=0;words>>version;if(keyword!="E999MATGRAPH"||version<1||version>Version)Fail("not an E999MATGRAPH file");header=true;continue;}
  if(keyword=="size"){if(!(words>>graph.size))Fail("invalid size on line "+std::to_string(number));continue;}
  if(keyword!="node")Fail("unknown line "+std::to_string(number));
  MaterialGraphNode node;if(!(words>>node.id>>node.type>>node.x>>node.y))Fail("invalid node on line "+std::to_string(number));
  std::string rest;std::getline(words,rest);size_t i=0;
  while(true){while(i<rest.size()&&(rest[i]==' '||rest[i]=='\t'))++i;if(i>=rest.size())break;const auto equals=rest.find('=',i);if(equals==std::string::npos)Fail("expected key=value on line "+std::to_string(number));
   const std::string key=rest.substr(i,equals-i);i=equals+1;std::string value;
   if(i<rest.size()&&rest[i]=='"'){std::istringstream quoted(rest.substr(i));if(!(quoted>>std::quoted(value)))Fail("bad string on line "+std::to_string(number));const auto used=quoted.tellg();i+=used<0?rest.size()-i:size_t(used);}
   else{const auto end=rest.find_first_of(" \t",i);value=rest.substr(i,end==std::string::npos?std::string::npos:end-i);i=end==std::string::npos?rest.size():end;}
   if(key.empty()||!node.values.emplace(key,value).second)Fail("repeated or empty key on line "+std::to_string(number));}
  graph.nodes.push_back(std::move(node));}
 if(!header)Fail("not an E999MATGRAPH file");
 std::sort(graph.nodes.begin(),graph.nodes.end(),[](auto& a,auto& b){return a.id<b.id;});graph.Validate();return graph;
}
MaterialGraph MaterialGraph::Load(const std::filesystem::path& path){std::ifstream in(path,std::ios::binary);if(!in)Fail("cannot open "+path.u8string());std::string text((std::istreambuf_iterator<char>(in)),{});return Parse(text);}
std::string MaterialGraph::Serialize()const{
 Validate();std::ostringstream out;out<<"E999MATGRAPH "<<Version<<"\nsize "<<size<<'\n';auto sorted=nodes;std::sort(sorted.begin(),sorted.end(),[](auto& a,auto& b){return a.id<b.id;});
 for(auto& n:sorted){out<<"node "<<n.id<<' '<<n.type<<' '<<std::setprecision(9)<<n.x<<' '<<n.y;for(auto& [key,value]:n.values){out<<' '<<key<<'=';if(key=="path")out<<std::quoted(value);else out<<value;}out<<'\n';}
 return out.str();
}
void MaterialGraph::Save(const std::filesystem::path& path)const{const auto text=Serialize();auto temporary=path;temporary+=".tmp";{std::ofstream out(temporary,std::ios::binary|std::ios::trunc);out<<text;if(!out)Fail("cannot write "+path.u8string());}std::filesystem::rename(temporary,path);}
MaterialGraph MaterialGraph::Starter(){
 MaterialGraph g;g.size=512;
 auto add=[&](std::uint32_t id,const char* type,float x,float y,std::map<std::string,std::string> values){g.nodes.push_back({id,type,x,y,std::move(values)});};
 add(1,"uv",0,120,{{"scale","2,2"}});
 add(2,"bricks",220,0,{{"uv","1"},{"rows","8"},{"columns","4"},{"mortar","0.08"},{"bevel","0.06"}});
 add(3,"noise",220,240,{{"uv","1"},{"scale","16"},{"octaves","4"}});
 add(4,"channel",440,0,{{"a","2"},{"index","1"}});
 add(5,"lerp",660,0,{{"a","6"},{"b","7"},{"t","4"}});
 add(6,"color",440,120,{{"color","0.35,0.12,0.07,1"}});
 add(7,"color",440,200,{{"color","0.55,0.24,0.14,1"}});
 add(8,"channel",440,320,{{"a","2"},{"index","0"}});
 add(9,"lerp",880,0,{{"a","10"},{"b","5"},{"t","8"}});
 add(10,"color",660,140,{{"color","0.42,0.40,0.36,1"}});
 add(11,"multiply",660,320,{{"a","8"},{"b","3"}});
 add(12,"normal",880,320,{{"height","11"},{"strength","1.5"}});
 add(13,"remap",880,200,{{"a","8"},{"to","0.95,0.7"}});
 add(14,"output",1100,120,{{"albedo","9"},{"normal","12"},{"roughness","13"},{"height","11"}});
 g.Validate();return g;
}

MaterialGraphBake BakeMaterialGraph(const MaterialGraph& graph,const std::filesystem::path& root,std::uint32_t size){
 if(!size)size=graph.size;if(size<MaterialGraph::MinSize||size>MaterialGraph::MaxSize)Fail("bake size out of range");
 MaterialGraphBake bake;bake.size=size;const auto* output=graph.Output();if(!output)return bake;
 Evaluator evaluator(graph,root,1.f/size);const auto& outputType=*MaterialGraph::Type("output");
 std::array<int,7> sources{};for(unsigned s=0;s<7;++s){auto found=output->values.find(outputType.inputs[s].name);sources[s]=found==output->values.end()?-1:evaluator.Index(Id(found->second));if(sources[s]>=0)bake.maps[s].resize(size_t(size)*size*4);}
 const unsigned threads=std::clamp(std::thread::hardware_concurrency(),1u,32u);std::atomic<std::uint32_t> nextRow{0};std::vector<std::thread> workers;std::exception_ptr error;std::mutex errorLock;
 for(unsigned t=0;t<threads;++t)workers.emplace_back([&]{try{std::vector<F4> memo(evaluator.Count());std::vector<std::uint32_t> stamps(evaluator.Count(),0);std::uint32_t stamp=0;
  for(std::uint32_t y;(y=nextRow++)<size;)for(std::uint32_t x=0;x<size;++x){++stamp;const float u=(x+.5f)/size,v=(y+.5f)/size;const size_t o=(size_t(y)*size+x)*4;
   for(unsigned s=0;s<7;++s){if(sources[s]<0)continue;const F4 c=evaluator.Eval(sources[s],u,v,memo.data(),stamps.data(),stamp);auto* p=&bake.maps[s][o];
    if(s==0||s==4){for(int k=0;k<3;++k)p[k]=LinearToSrgb8(c[k]);p[3]=s==0?Unorm8(c[3]):255;}
    else if(s==1){for(int k=0;k<3;++k)p[k]=Unorm8(c[k]);p[3]=255;}
    else{p[0]=p[1]=p[2]=Unorm8(c[0]);p[3]=255;}}}}
  catch(...){std::lock_guard lock(errorLock);if(!error)error=std::current_exception();nextRow=size;}});
 for(auto& w:workers)w.join();if(error)std::rethrow_exception(error);return bake;
}
std::vector<std::uint8_t> PreviewMaterialGraph(const MaterialGraph& graph,const std::filesystem::path& root,std::uint32_t node,std::uint32_t size){
 if(size<1||size>1024)Fail("preview size out of range");Evaluator evaluator(graph,root,1.f/graph.size);const int index=evaluator.Index(node);if(index<0)Fail("no node "+std::to_string(node));
 std::vector<std::uint8_t> pixels(size_t(size)*size*4,255);if(evaluator.At(index).type->name==std::string("output"))return pixels;
 std::vector<F4> memo(evaluator.Count());std::vector<std::uint32_t> stamps(evaluator.Count(),0);std::uint32_t stamp=0;
 for(std::uint32_t y=0;y<size;++y)for(std::uint32_t x=0;x<size;++x){const F4 c=evaluator.Eval(index,(x+.5f)/size,(y+.5f)/size,memo.data(),stamps.data(),++stamp);for(int k=0;k<3;++k)pixels[(size_t(y)*size+x)*4+k]=LinearToSrgb8(c[k]);}
 return pixels;
}
std::array<float,4> EvaluateMaterialGraph(const MaterialGraph& graph,const std::filesystem::path& root,std::uint32_t node,float u,float v){
 Evaluator evaluator(graph,root,1.f/graph.size);const int index=evaluator.Index(node);if(index<0)Fail("no node "+std::to_string(node));if(evaluator.At(index).type->name==std::string("output"))Fail("evaluate an input of the output node");
 std::vector<F4> memo(evaluator.Count());std::vector<std::uint32_t> stamps(evaluator.Count(),0);return evaluator.Eval(index,u,v,memo.data(),stamps.data(),1);
}
}
