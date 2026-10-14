#include "Engine/assets/E999File.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/authoring/ProjectDocument.h"
#include <algorithm>
#include <filesystem>
#include <iostream>
int main(int argc,char** argv){try{
    if(argc!=2)throw std::runtime_error("Usage: OmmFixtureTests output-project-folder");
    auto root=std::filesystem::absolute(std::filesystem::u8path(argv[1]));std::filesystem::create_directories(root/"Assets");
    e999::ModelAsset asset;e999::AssetMesh mesh;mesh.name="CutoutCube";
    for(const auto& source:e999::CubeMesh::Vertices){e999::AssetVertex vertex;std::copy(std::begin(source.position),std::end(source.position),vertex.position.begin());std::copy(std::begin(source.normal),std::end(source.normal),vertex.normal.begin());std::copy(std::begin(source.uv),std::end(source.uv),vertex.uv.begin());mesh.vertices.push_back(vertex);}
    mesh.indices.assign(e999::CubeMesh::Indices.begin(),e999::CubeMesh::Indices.end());asset.meshes.push_back(std::move(mesh));
    e999::AssetMaterial material;material.name="AlphaCutout";material.alphaMasked=true;material.doubleSided=true;material.albedoTexture="Cutout.png";material.roughness=.7f;asset.materials.push_back(material);
    e999::AssetObject object;object.name="Cutout";object.scale={3,3,3};asset.objects.push_back(object);e999::E999File::Save(root/"Assets/Cutout.E999",asset);
    e999::ProjectDocument project;project.root=root;project.Empty();project.AddModel("Assets/Cutout.E999");project.Save(root/"Omm.e999project");std::cout<<"Native alpha test fixture saved. Add Cutout.png and the test script before running.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
