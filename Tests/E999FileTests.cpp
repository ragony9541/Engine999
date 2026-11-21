#include "Engine/assets/E999File.h"
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>

using namespace e999;
using Bytes = std::vector<unsigned char>;

void CheckAt(bool value, int line) { if (!value) throw std::runtime_error("test failed at line " + std::to_string(line)); }
#define Check(value) CheckAt((value), __LINE__)
template<class F> void Reject(F action)
{
    bool rejected = false;
    try { action(); } catch (const std::runtime_error&) { rejected = true; }
    Check(rejected);
}
Bytes Read(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    Check(static_cast<bool>(file));
    return Bytes(std::istreambuf_iterator<char>(file), {});
}
void Put(Bytes& bytes, std::size_t offset, std::uint32_t value)
{
    for (int i = 0; i < 4; ++i) bytes.at(offset + i) = static_cast<unsigned char>(value >> (i * 8));
}

int main(int argc, char** argv)
{
    try
    {
        Check(argc == 2);
        const std::filesystem::path directory = argv[1];
        std::filesystem::create_directories(directory);
        ModelAsset asset;
        AssetMesh mesh;
        mesh.name = "Cube";
        for (int i = 0; i < 8; ++i)
        {
            AssetVertex vertex;
            vertex.position = { (i & 1) ? 1.f : -1.f, (i & 2) ? 1.f : -1.f, (i & 4) ? 1.f : -1.f };
            vertex.normal = { vertex.position[0] * .57735026f, vertex.position[1] * .57735026f, vertex.position[2] * .57735026f };
            vertex.tangent = { 0, 0, 1, -1 };
            vertex.uv = { .25f, .75f };
            vertex.color = { .1f, .2f, .3f, .4f };
            mesh.vertices.push_back(vertex);
        }
        mesh.indices = {0,2,1,1,2,3,4,5,6,5,7,6,0,4,2,4,6,2,1,3,5,5,3,7,0,1,4,1,5,4,2,6,3,3,6,7};
        asset.meshes.push_back(mesh);
        AssetMaterial material;
        material.characterType=1;material.scatter=.65f;material.wetness=.7f;material.anisotropy=.8f;
        material.name = u8"유리 재질";
        material.baseColor = {.1f,.2f,.3f,.4f};
        material.uvScale = {2,3};
        material.roughness = .2f; material.metallic = .3f; material.normalStrength = .4f;
        material.alphaCutoff = .6f; material.indexOfRefraction = 1.4f;
        material.transmission = .7f; material.thickness = .8f;
        material.alphaMasked = true; material.doubleSided = true; material.glass = true;
        material.albedoTexture = "Textures/Color.png"; material.normalTexture = "Textures/Normal.png";
        material.roughnessTexture = "Textures/Roughness.png"; material.metallicTexture = "Textures/Metallic.png";
        material.heightTexture = "Textures/Height.png"; material.heightScale = .02f; // v8
        material.coatTexture = "Textures/Coat.png"; material.sheenTexture = "Textures/Sheen.png"; material.anisotropyTexture = "Textures/Aniso.png"; material.anisotropyStrength = .7f; material.anisotropyRotation = 1.25f; // v9
        material.coatNormal = true; // v10
        asset.materials.push_back(material);
        asset.materials.push_back(AssetMaterial{});
        AssetObject object;
        object.name = "First"; object.position = {1,2,3}; object.rotation = {.1f,.2f,.3f}; object.scale = {2,3,4};
        asset.objects.push_back(object);
        object.name = "Second"; object.material = 1; object.castsShadow = false;
        asset.objects.push_back(object);
        const auto path = directory / "Cube.E999";
        E999File::Save(path, asset);
        const auto loaded = E999File::Load(path);
        Check(loaded.meshes.size() == 1 && loaded.materials.size() == 2 && loaded.objects.size() == 2);
        Check(loaded.objects[1].mesh == 0 && loaded.objects[1].material == 1 && !loaded.objects[1].castsShadow);
        Check(loaded.materials[0].heightTexture == "Textures/Height.png" && loaded.materials[0].heightScale == .02f && loaded.materials[1].heightTexture.empty());
        Check(loaded.materials[0].coatTexture == "Textures/Coat.png" && loaded.materials[0].sheenTexture == "Textures/Sheen.png" && loaded.materials[0].anisotropyTexture == "Textures/Aniso.png" && loaded.materials[0].anisotropyStrength == .7f && loaded.materials[0].anisotropyRotation == 1.25f && loaded.materials[1].coatTexture.empty());
        Check(loaded.materials[0].coatNormal && !loaded.materials[1].coatNormal);
        E999File::Save(directory / "RoundTrip.E999", loaded);
        const auto bytes = Read(path);
        Check(bytes == Read(directory / "RoundTrip.E999"));
        Check(bytes[0] == 'E' && bytes[1] == '9' && bytes[4] == E999File::Version);
        Bytes legacy(bytes.begin(),bytes.begin()+48);for(unsigned i=0;i<8;++i)legacy.insert(legacy.end(),bytes.begin()+48+i*96+32,bytes.begin()+48+(i+1)*96);auto rest=48+8*96;auto indexBytes=asset.meshes[0].indices.size()*4;legacy.insert(legacy.end(),bytes.begin()+rest,bytes.begin()+rest+indexBytes);size_t cursor=rest+indexBytes+8;auto u32=[&](size_t offset){return std::uint32_t(bytes.at(offset))|(std::uint32_t(bytes.at(offset+1))<<8)|(std::uint32_t(bytes.at(offset+2))<<16)|(std::uint32_t(bytes.at(offset+3))<<24);};for(auto& ignored:asset.materials){auto begin=cursor;cursor+=4+u32(cursor);cursor+=56;for(int j=0;j<4;++j)cursor+=4+u32(cursor);legacy.insert(legacy.end(),bytes.begin()+begin,bytes.begin()+cursor);cursor+=16;/* v5: emissive, strength, two maps, occlusion strength */cursor+=16;cursor+=4+u32(cursor);cursor+=4+u32(cursor);cursor+=4;/* v6: clear coat, roughness, sheen RGB, sheen roughness */cursor+=24;/* v8: height map, height scale */cursor+=4+u32(cursor);cursor+=4;/* v9: three layer maps, anisotropy strength / rotation */for(int j=0;j<3;++j)cursor+=4+u32(cursor);cursor+=8;/* v10: coat normal flag */cursor+=4;}legacy.insert(legacy.end(),bytes.begin()+cursor,bytes.end()-8);Put(legacy,4,1);Put(legacy,8,static_cast<std::uint32_t>(legacy.size()));{std::ofstream old(directory/"LegacyV1.E999",std::ios::binary);old.write(reinterpret_cast<const char*>(legacy.data()),legacy.size());}auto old=E999File::Load(directory/"LegacyV1.E999");Check(old.meshes.size()==1&&old.bones.empty()&&old.meshes[0].vertices[0].weights[0]==0);
        Bytes legacy2(bytes.begin(),bytes.begin()+48);legacy2.insert(legacy2.end(),bytes.begin()+48,bytes.begin()+rest+indexBytes);size_t cursor2=rest+indexBytes+8;for(auto& ignored:asset.materials){auto begin=cursor2;cursor2+=4+u32(cursor2);cursor2+=56;for(int j=0;j<4;++j)cursor2+=4+u32(cursor2);legacy2.insert(legacy2.end(),bytes.begin()+begin,bytes.begin()+cursor2);cursor2+=16;cursor2+=16;cursor2+=4+u32(cursor2);cursor2+=4+u32(cursor2);cursor2+=4;cursor2+=24;cursor2+=4+u32(cursor2);cursor2+=4;for(int j=0;j<3;++j)cursor2+=4+u32(cursor2);cursor2+=12;}legacy2.insert(legacy2.end(),bytes.begin()+cursor2,bytes.end());Put(legacy2,4,2);Put(legacy2,8,static_cast<std::uint32_t>(legacy2.size()));{std::ofstream old2(directory/"LegacyV2.E999",std::ios::binary);old2.write(reinterpret_cast<const char*>(legacy2.data()),legacy2.size());}auto v2=E999File::Load(directory/"LegacyV2.E999");Check(v2.meshes.size()==1&&v2.materials[0].characterType==0&&v2.meshes[0].morphs.empty());
        auto corrupt = [&](Bytes data)
        {
            const auto bad = directory / "Invalid.E999";
            std::ofstream file(bad, std::ios::binary | std::ios::trunc);
            file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
            file.close(); Check(static_cast<bool>(file));
            Reject([&] { E999File::Load(bad); });
        };
        for (auto offset : {0u,4u,8u,12u,16u,28u,32u,40u})
        {
            auto data = bytes; Put(data, offset, 0xffffffff); corrupt(data);
        }
        for (std::size_t size = 0; size < bytes.size(); ++size)
        {
            auto data = Bytes(bytes.begin(), bytes.begin() + size);
            if (size >= 32) Put(data, 8, static_cast<std::uint32_t>(size));
            corrupt(data);
        }
        auto data = bytes; data.push_back(0); Put(data, 8, static_cast<std::uint32_t>(data.size())); corrupt(data);
        data = bytes; Put(data, 48 + 8 * 96, 8); corrupt(data);
        auto invalid = asset; invalid.meshes[0].indices[0] = 8;
        Reject([&] { E999File::Save(path, invalid); });
        Check(Read(path) == bytes);
        invalid = asset; invalid.materials[0].albedoTexture = "../outside.png";
        Reject([&] { E999File::Validate(invalid); });
        invalid = asset; invalid.objects[0].mesh = 1;
        Reject([&] { E999File::Validate(invalid); });
        invalid = asset; invalid.meshes[0].vertices[0].position[0] = std::numeric_limits<float>::quiet_NaN();
        Reject([&] { E999File::Validate(invalid); });
        E999File::Save(directory / "Empty.E999", ModelAsset{});
        Check(E999File::Load(directory / "Empty.E999").objects.empty());
        std::cout << "E999 round-trip, shared references, malformed files and validation passed.\n";
        return 0;
    }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
