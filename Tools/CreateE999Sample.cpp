#include "Engine/assets/E999File.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include <algorithm>
#include <iostream>

int main(int argc, char** argv)
{
    try
    {
        if (argc != 2) return 1;
        e999::ModelAsset asset;
        e999::AssetMesh mesh;
        mesh.name = "DemoCube";
        for (const auto& source : e999::CubeMesh::Vertices)
        {
            e999::AssetVertex vertex;
            std::copy_n(source.position, 3, vertex.position.begin());
            std::copy_n(source.normal, 3, vertex.normal.begin());
            std::copy_n(source.uv, 2, vertex.uv.begin());
            vertex.tangent = source.normal[0] != 0 ? std::array<float, 4>{0,0,1,1} : std::array<float, 4>{1,0,0,1};
            mesh.vertices.push_back(vertex);
        }
        mesh.indices.assign(e999::CubeMesh::Indices.begin(), e999::CubeMesh::Indices.end());
        asset.meshes.push_back(mesh);
        e999::AssetMaterial material;
        material.name = "MagentaChecker";
        material.baseColor = {1,.05f,.6f,1};
        material.roughness = .35f;
        material.albedoTexture = "Textures/Checker.png";
        asset.materials.push_back(material);
        e999::AssetObject object;
        object.name = "LoadedCube";
        object.position = {-2.6f,-.25f,-1};
        object.rotation = {0,.45f,0};
        asset.objects.push_back(object);
        const std::filesystem::path path = argv[1];
        std::filesystem::create_directories(path.parent_path());
        e999::E999File::Save(path, asset);
        return 0;
    }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}


