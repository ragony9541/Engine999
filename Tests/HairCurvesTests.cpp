#include "Engine/assets/HairCurves.h"
#include <windows.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace e999;
int main(){try{
 auto root=std::filesystem::temp_directory_path()/(L"E999-Hair-"+std::to_wstring(GetTickCount64()));std::filesystem::create_directory(root);auto source=root/L"hair.e999curves";
 {std::ofstream out(source);out<<"E999_CURVES 1 2 .2 .08 .03 .3\n0 0 0 .002 0 1 0 .001\n0 1 0 .001 .1 2 0 .0005\n";}
 auto asset=LoadHairCurves(source);if(asset.materials[0].characterType!=3||asset.meshes[0].vertices.size()!=72||asset.meshes[0].indices.size()!=72)throw std::runtime_error("Curve SDK did not generate six-sided tube geometry.");
 auto native=ReadHairCurveData(source);if(native.endpoints.size()!=4||native.endpoints[0].radius!=.002f||native.endpoints[3].position[1]!=2)throw std::runtime_error("Native curve endpoints or radii were lost.");
 auto model=root/L"hair.E999";E999File::Save(model,asset);auto restored=E999File::Load(model);if(restored.materials[0].characterType!=3||restored.meshes[0].vertices[0].uv==restored.meshes[0].vertices[1].uv)throw std::runtime_error("Hair material/tangent UV roundtrip failed.");
 for(auto text:{"E999_CURVES 1 0 .2 .1 .1 .3", "E999_CURVES 1 100001 .2 .1 .1 .3", "E999_CURVES 1 1 .2 .1 .1 .3\n0 0 0 .01 0 0 0 .01", "E999_CURVES 1 1 .2 .1 .1 .3\n0 0 0 -.01 0 1 0 .01", "E999_CURVES 1 1 .2 .1 .1 .3\n0 0 0 .01"}){std::ofstream out(source);out<<text;out.close();bool rejected=false;try{LoadHairCurves(source);}catch(const std::exception&){rejected=true;}if(!rejected)throw std::runtime_error("Invalid curve source accepted.");}
 std::cout<<"RTXCR curves geometry/material/UV roundtrip and invalid sources passed.\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
