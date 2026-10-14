#include "EyeModel.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace e999 { namespace {
constexpr float Pi=3.14159265358979323846f;
void Validate(const EyeModelSettings& s){
 if(!std::isfinite(s.radius)||s.radius<.005f||s.radius>1||!std::isfinite(s.pupilRadius)||s.pupilRadius<s.radius*.03f||s.pupilRadius>s.radius*.4f||s.radialSegments<8||s.radialSegments>128||s.angularSegments<16||s.angularSegments>256)throw std::invalid_argument("Eye radius .005..1, pupil/radius .03.. .4, radial segments8..128 and angular segments16..256 required.");
 for(float c:s.irisColor)if(!std::isfinite(c)||c<0||c>1)throw std::invalid_argument("Eye iris color must be0..1.");
}
using Profile=std::vector<std::array<float,2>>;
AssetMesh Revolve(const std::string& name,const Profile& profile,unsigned segments){
 AssetMesh mesh;mesh.name=name;std::vector<unsigned> starts,counts;
 for(const auto& point:profile){starts.push_back(unsigned(mesh.vertices.size()));unsigned count=point[0]<1e-8f?1:segments;counts.push_back(count);for(unsigned i=0;i<count;++i){float angle=2*Pi*i/segments;AssetVertex v;v.position={point[0]*std::cos(angle),point[0]*std::sin(angle),point[1]};v.normal={0,0,0};v.uv={float(i)/segments,float(starts.size()-1)/float(profile.size()-1)};mesh.vertices.push_back(v);}}
 auto triangle=[&](unsigned a,unsigned b,unsigned c){mesh.indices.insert(mesh.indices.end(),{a,b,c});};
 for(unsigned ring=1;ring<profile.size();++ring)for(unsigned i=0;i<segments;++i){unsigned next=(i+1)%segments,previous=starts[ring-1],current=starts[ring];if(counts[ring-1]==1)triangle(previous,current+next,current+i);else if(counts[ring]==1)triangle(previous+i,previous+next,current);else{triangle(previous+i,current+next,current+i);triangle(previous+i,previous+next,current+next);}}
 for(size_t i=0;i<mesh.indices.size();i+=3){auto& a=mesh.vertices[mesh.indices[i]];auto& b=mesh.vertices[mesh.indices[i+1]];auto& c=mesh.vertices[mesh.indices[i+2]];std::array<float,3> u,v,n;for(unsigned k=0;k<3;++k){u[k]=b.position[k]-a.position[k];v[k]=c.position[k]-a.position[k];}n={u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]};for(auto* vertex:{&a,&b,&c})for(unsigned k=0;k<3;++k)vertex->normal[k]+=n[k];}
 for(auto& v:mesh.vertices){float length=std::sqrt(v.normal[0]*v.normal[0]+v.normal[1]*v.normal[1]+v.normal[2]*v.normal[2]);if(length<1e-20f)throw std::runtime_error("Degenerate eye surface.");for(float& c:v.normal)c/=length;v.tangent={1,0,0,1};}return mesh;
}
Profile Sphere(float radius,float first,float zScale,float zCenter,unsigned steps){Profile result;for(unsigned i=0;i<=steps;++i){float angle=first+(Pi-first)*i/steps;result.push_back({std::max(0.f,radius*std::sin(angle)),zCenter-radius*zScale*std::cos(angle)});}result.back()[0]=0;return result;}
Profile BulgedEye(float radius,float curvature,unsigned steps){
 float rim=radius*std::sin(.55f),rimZ=-radius*std::cos(.55f),apex=rimZ-curvature+std::sqrt(curvature*curvature-rim*rim);Profile profile;
 for(unsigned i=0;i<=steps;++i){float r=rim*i/steps;profile.push_back({r,apex+curvature-std::sqrt(curvature*curvature-r*r)});}
 auto body=Sphere(radius,.55f,1,0,steps);profile.insert(profile.end(),body.begin()+1,body.end());return profile;
}
AssetMaterial Glass(const std::string& name,float ior,float scale){AssetMaterial m;m.name=name;m.characterType=2;m.glass=true;m.indexOfRefraction=ior;m.roughness=.01f;m.wetness=0;m.transmission=.9999f;m.thickness=.005f*scale;return m;}
void Add(ModelAsset& model,AssetMesh mesh,AssetMaterial material){AssetObject object;object.name=mesh.name;object.mesh=unsigned(model.meshes.size());object.material=unsigned(model.materials.size());model.meshes.push_back(std::move(mesh));model.materials.push_back(std::move(material));model.objects.push_back(std::move(object));}
}
ModelAsset BuildAnatomicalEye(const EyeModelSettings& s){
 Validate(s);float scale=s.radius/.012f;ModelAsset model;
 // Nested closed volumes give air->cornea->aqueous->lens transitions to the
 // existing exact-Fresnel/Snell medium stack. The sclera hides the rear shell.
 Add(model,Revolve("Cornea",BulgedEye(.01185f*scale,.0077f*scale,s.radialSegments),s.angularSegments),Glass("Cornea 1.376",1.376f,scale));
 Add(model,Revolve("Aqueous and vitreous",BulgedEye(.01130f*scale,.0077f*scale,s.radialSegments),s.angularSegments),Glass("Aqueous 1.336",1.336f,scale));
 Add(model,Revolve("Crystalline lens",Sphere(.0045f*scale,0,.002f/.0045f,-.0042f*scale,s.radialSegments),s.angularSegments),Glass("Lens 1.422",1.422f,scale));
 AssetMaterial sclera;sclera.name="Wet sclera";sclera.characterType=2;sclera.baseColor={.88f,.87f,.83f,1};sclera.roughness=.35f;sclera.wetness=.45f;
 Add(model,Revolve("Sclera with corneal aperture",Sphere(s.radius,.55f,1,0,s.radialSegments),s.angularSegments),sclera);
 AssetMaterial iris;iris.name="Iris";iris.characterType=2;iris.roughness=.55f;iris.wetness=0;iris.doubleSided=true;iris.albedoTexture="AnatomicalEye_iris.png";
 float irisRadius=.0055f*scale;auto irisMesh=Revolve("Iris with open pupil",{{s.pupilRadius,-.009f*scale},{irisRadius,-.009f*scale}},s.angularSegments);for(auto& vertex:irisMesh.vertices)vertex.uv={vertex.position[0]/(2*irisRadius)+.5f,vertex.position[1]/(2*irisRadius)+.5f};Add(model,std::move(irisMesh),iris);
 AssetMaterial retina;retina.name="Dark retinal backing";retina.baseColor={.0003f,.0002f,.00015f,1};retina.roughness=1;retina.doubleSided=true;
 Add(model,Revolve("Retinal backing",Sphere(.0107f*scale,Pi*.5f,1,0,s.radialSegments),s.angularSegments),retina);
 E999File::Validate(model);return model;
}
ConverterImage BuildIrisTexture(const EyeModelSettings& s,unsigned size){
 Validate(s);if(size<64||size>1024)throw std::invalid_argument("Iris texture size must be64..1024.");ConverterImage image;image.width=image.height=size;image.pixels.resize(size_t(size)*size*4);
 for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x){float dx=(float(x)+.5f)/size*2-1,dy=(float(y)+.5f)/size*2-1,r=std::sqrt(dx*dx+dy*dy),angle=std::atan2(dy,dx);float radial=.65f+.18f*std::sin(angle*67+std::sin(angle*13)*2+r*20)+.12f*std::sin(angle*113-r*55);float limbal=1-.65f*std::clamp((r-.85f)/.15f,0.f,1.f);for(unsigned c=0;c<3;++c)image.pixels[(size_t(y)*size+x)*4+c]=static_cast<unsigned char>(std::clamp(s.irisColor[c]*radial*limbal,0.f,1.f)*255+.5f);image.pixels[(size_t(y)*size+x)*4+3]=255;}return image;
}
}
