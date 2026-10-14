#include "Tools/AnatomicalEye/EyeModel.h"
#include <map>
#include <cmath>
#include <iostream>
#include <stdexcept>
static void Need(bool value,const char* reason){if(!value)throw std::runtime_error(reason);}
int main(){try{
 auto model=e999::BuildAnatomicalEye();Need(model.meshes.size()==6&&model.materials.size()==6&&model.objects.size()==6,"Missing anatomical eye parts");
 for(unsigned meshIndex=0;meshIndex<3;++meshIndex){const auto& mesh=model.meshes[meshIndex];std::map<std::pair<unsigned,unsigned>,unsigned> edges;double volume=0;for(size_t i=0;i<mesh.indices.size();i+=3){unsigned indices[3]={mesh.indices[i],mesh.indices[i+1],mesh.indices[i+2]};for(unsigned edge=0;edge<3;++edge){unsigned a=indices[edge],b=indices[(edge+1)%3];if(a>b)std::swap(a,b);++edges[{a,b}];}const auto& a=mesh.vertices[indices[0]].position;const auto& b=mesh.vertices[indices[1]].position;const auto& c=mesh.vertices[indices[2]].position;volume+=(double(a[0])*(b[1]*c[2]-b[2]*c[1])+double(a[1])*(b[2]*c[0]-b[0]*c[2])+double(a[2])*(b[0]*c[1]-b[1]*c[0]))/6;}for(auto& edge:edges)Need(edge.second==2,"Optical eye volume is not closed/manifold");Need(volume>0,"Optical eye volume has inward winding");Need(model.materials[meshIndex].glass,"Eye volume is not refractive");}
 for(const auto& vertex:model.meshes[4].vertices){float radius=std::hypot(vertex.position[0],vertex.position[1]);Need(radius>=.001999f,"Iris covers the pupil opening");}
 auto image=e999::BuildIrisTexture();Need(image.width==256&&image.height==256&&image.pixels.size()==256*256*4,"Iris atlas missing");
 bool rejected=false;try{e999::EyeModelSettings invalid;invalid.pupilRadius=.006f;e999::BuildAnatomicalEye(invalid);}catch(const std::invalid_argument&){rejected=true;}Need(rejected,"Invalid pupil radius accepted");
 std::cout<<"Eye closed volumes, outward winding, open pupil, iris atlas and parameter limits passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
