#include "E999File.h"
#include "Terrain.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>
#include <set>

namespace e999
{
    namespace
    {
        // The header stores the file size as a u32; stay below 2 GiB for streamoff/int math.
        constexpr std::size_t MaxFileBytes = 2047ull * 1024 * 1024;
        constexpr std::uint32_t MaxRecords = 65536;
        constexpr std::uint32_t MaxMeshVertices = 4000000, MaxMeshIndices = 24000000;
        constexpr std::uint32_t MaxStringBytes = 4096;
        static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);

        void Require(bool valid, const char* message)
        {
            if (!valid) throw std::runtime_error(std::string("E999: ") + message);
        }
        template<std::size_t N> void Finite(const std::array<float, N>& values)
        {
            for (float value : values) Require(std::isfinite(value), "non-finite value");
        }
        void Text(const std::string& text)
        {
            Require(text.size() <= MaxStringBytes && text.find('\0') == std::string::npos, "invalid string");
        }
        void TexturePath(const std::string& path)
        {
            Text(path);
            if (path.empty()) return;
            Require(path.front() != '/' && path.find('\\') == std::string::npos
                && path.find(':') == std::string::npos, "texture path must be relative with forward slashes");
            std::size_t begin = 0;
            while (begin < path.size())
            {
                const auto end = path.find('/', begin);
                const auto part = path.substr(begin, end == std::string::npos ? end : end - begin);
                Require(!part.empty() && part != "." && part != "..", "invalid texture path component");
                if (end == std::string::npos) break;
                begin = end + 1;
            }
            Require(path.back() != '/', "texture path cannot end in slash");
        }
        void Unit(float value) { Require(std::isfinite(value) && value >= 0 && value <= 1, "value outside [0,1]"); }
        struct Writer
        {
            std::vector<unsigned char> bytes;
            void U32(std::uint32_t value)
            {
                Require(bytes.size() <= MaxFileBytes - 4, "file size limit exceeded");
                for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<unsigned char>(value >> (i * 8)));
            }
            void F32(float value) { std::uint32_t bits; std::memcpy(&bits, &value, 4); U32(bits); }
            template<std::size_t N> void Floats(const std::array<float, N>& values) { for (float v : values) F32(v); }
            void String(const std::string& value)
            {
                U32(static_cast<std::uint32_t>(value.size()));
                Require(value.size() <= MaxFileBytes - bytes.size(), "file size limit exceeded");
                bytes.insert(bytes.end(), value.begin(), value.end());
            }
        };
        struct Reader
        {
            const std::vector<unsigned char>& bytes;
            std::size_t cursor = 0;
            std::uint32_t U32()
            {
                Require(bytes.size() - cursor >= 4, "truncated file");
                std::uint32_t value = 0;
                for (int i = 0; i < 4; ++i) value |= static_cast<std::uint32_t>(bytes[cursor++]) << (i * 8);
                return value;
            }
            float F32() { auto bits = U32(); float value; std::memcpy(&value, &bits, 4); return value; }
            template<std::size_t N> void Floats(std::array<float, N>& values) { for (float& v : values) v = F32(); }
            std::string String()
            {
                const auto size = U32();
                Require(size <= MaxStringBytes && size <= bytes.size() - cursor, "invalid string length");
                std::string value(reinterpret_cast<const char*>(bytes.data() + cursor), size);
                cursor += size;
                return value;
            }
        };
    }

    void E999File::Validate(const ModelAsset& asset)
    {
        Require(asset.meshes.size() <= MaxRecords && asset.materials.size() <= MaxRecords
            && asset.objects.size() <= MaxRecords, "record count limit exceeded");
        Require(asset.bones.size()<=256&&asset.clips.size()<=128,"skeleton limits exceeded (256 bones, 128 clips)");
        for(size_t i=0;i<asset.bones.size();++i){const auto& b=asset.bones[i];Text(b.name);Require(b.parent>=-1&&b.parent<int(i),"bones must be parent-first");Finite(b.position);Finite(b.rotation);Finite(b.scale);Finite(b.inverseBind);auto& m=b.inverseBind;float determinant=m[0]*(m[5]*m[10]-m[6]*m[9])-m[1]*(m[4]*m[10]-m[6]*m[8])+m[2]*(m[4]*m[9]-m[5]*m[8]);Require(m[3]==0&&m[7]==0&&m[11]==0&&m[15]==1&&std::abs(determinant)>1e-10f,(std::string("invalid inverse bind matrix (bone \"")+b.name+"\")").c_str());float length=0;for(auto v:b.rotation)length+=v*v;Require(length>.99f&&length<1.01f,"bone rotation must be normalized");for(auto v:b.scale)Require(v>0,"invalid bone scale");}
        std::set<std::string> names;for(auto& c:asset.clips){Text(c.name);Require(!c.name.empty()&&names.insert(c.name).second,"animation names must be nonempty and unique");Require(std::isfinite(c.duration)&&c.duration>0&&c.duration<=3600&&c.tracks.size()<=384,"invalid animation clip");for(auto& t:c.tracks){Require(t.bone<asset.bones.size()&&t.channel<=3&&!t.keys.empty()&&t.keys.size()<=10000,"invalid animation track");float previous=-1;for(auto& k:t.keys){Require(std::isfinite(k.time)&&k.time>=0&&k.time>previous&&k.time<=c.duration,"invalid key time");Finite(k.value);if(t.channel==1){float length=0;for(auto v:k.value)length+=v*v;Require(length>.99f&&length<1.01f,"key quaternion must be normalized");}if(t.channel==3)for(float value:k.value)Require(std::abs(value)<=2,"morph animation weight exceeds -2..2");if(t.channel==2)for(unsigned axis=0;axis<3;++axis)Require(k.value[axis]>0,"animation scale must be positive");previous=k.time;}}}
        for (const auto& mesh : asset.meshes)
        {
            Text(mesh.name);
            Require(!mesh.vertices.empty() && mesh.vertices.size() <= MaxMeshVertices, "invalid vertex count");
            Require(!mesh.indices.empty() && mesh.indices.size() <= MaxMeshIndices && mesh.indices.size() % 3 == 0, "invalid triangle index count");
            for (const auto& vertex : mesh.vertices)
            {
                Finite(vertex.weights);float total=0;for(unsigned i=0;i<4;++i){Require(vertex.weights[i]>=0,"negative skin weight");total+=vertex.weights[i];if(vertex.weights[i]>0)Require(vertex.joints[i]<asset.bones.size(),"invalid skin joint");}Require(total==0||(total>.999f&&total<1.001f),"skin weights must sum to one");Finite(vertex.position); Finite(vertex.normal); Finite(vertex.tangent); Finite(vertex.uv); Finite(vertex.color);
                const auto& n = vertex.normal;
                Require(n[0]*n[0] + n[1]*n[1] + n[2]*n[2] > 1e-12f, "zero normal");
                Require(vertex.tangent[3] == -1 || vertex.tangent[3] == 1 || vertex.tangent[3] == 0, "invalid tangent handedness (w must be -1, 1, or 0 = no tangent)");
            }
            Require(mesh.morphs.size()<=MaxMorphTargets,"morph target limit is twelve per part");for(auto& morph:mesh.morphs){Text(morph.name);Require(!morph.name.empty()&&std::isfinite(morph.weight)&&std::abs(morph.weight)<=2&&morph.positions.size()==mesh.vertices.size()&&morph.normals.size()==mesh.vertices.size(),"invalid morph target");for(auto& v:morph.positions)Finite(v);for(auto& v:morph.normals)Finite(v);}if(!mesh.morphs.empty())Require(mesh.morphNode<asset.bones.size(),"invalid morph node");
            for (auto index : mesh.indices) Require(index < mesh.vertices.size(), "index outside vertex buffer");
        }
        for (const auto& material : asset.materials)
        {
            Require(material.characterType<=3&&std::isfinite(material.scatter)&&material.scatter>=0&&material.scatter<=1&&std::isfinite(material.wetness)&&material.wetness>=0&&material.wetness<=1&&std::isfinite(material.anisotropy)&&material.anisotropy>=0&&material.anisotropy<=1,"invalid character material");Text(material.name); Finite(material.baseColor); Finite(material.uvScale);
            for (float v : material.baseColor) Unit(v);
            Unit(material.roughness); Unit(material.metallic); Unit(material.alphaCutoff); Unit(material.transmission);
            Require(std::isfinite(material.normalStrength) && material.normalStrength >= 0, "invalid normal strength");
            Require(std::isfinite(material.indexOfRefraction) && material.indexOfRefraction >= 1 && material.indexOfRefraction <= 2.5f, "invalid IOR");
            Require(std::isfinite(material.thickness) && material.thickness >= 0, "invalid thickness");
            TexturePath(material.albedoTexture); TexturePath(material.normalTexture);
            TexturePath(material.roughnessTexture); TexturePath(material.metallicTexture);
            Finite(material.emissive); for (float v : material.emissive) Unit(v);
            Require(std::isfinite(material.emissiveStrength) && material.emissiveStrength >= 0 && material.emissiveStrength <= 1000, "emissive strength outside 0..1000");
            Unit(material.occlusionStrength); TexturePath(material.emissiveTexture); TexturePath(material.occlusionTexture);
            for (auto* path : material.TexturePaths()) TexturePath(*path);
            Unit(material.clearcoat); Unit(material.clearcoatRoughness); Finite(material.sheenColor); for (float v : material.sheenColor) Unit(v); Unit(material.sheenRoughness);
            Require(std::isfinite(material.heightScale) && material.heightScale >= 0 && material.heightScale <= 0.2f, "height scale outside 0..0.2"); Require(std::isfinite(material.anisotropyStrength) && material.anisotropyStrength >= 0 && material.anisotropyStrength <= 1 && std::isfinite(material.anisotropyRotation) && std::abs(material.anisotropyRotation) <= 100, "anisotropy outside 0..1 / rotation not finite");
            for (unsigned i = 0; i < 4; ++i) Require(std::isfinite(material.layerMeters[i]) && material.layerMeters[i] > 0, "invalid terrain layer tiling"), Unit(material.layerRoughness[i]);
        }
        for (const auto& object : asset.objects)
        {
            Text(object.name);
            Require(object.mesh < asset.meshes.size() && object.material < asset.materials.size(), "invalid object reference");
            Finite(object.position); Finite(object.rotation); Finite(object.scale);
            for (float value : object.scale) Require(value > 0, "scale must be positive");
        }
    }

    void E999File::Save(const std::filesystem::path& path, const ModelAsset& asset)
    {
        Validate(asset);
        for (const auto& m : asset.materials) Require(!m.terrain, "terrain materials are generated from .e999terrain and cannot be saved");
        Writer w;
        w.U32(0x39393945); w.U32(Version); w.U32(0); w.U32(0);
        w.U32(static_cast<std::uint32_t>(asset.meshes.size()));
        w.U32(static_cast<std::uint32_t>(asset.materials.size()));
        w.U32(static_cast<std::uint32_t>(asset.objects.size())); w.U32(0);
        for (const auto& mesh : asset.meshes)
        {
            w.String(mesh.name);
            w.U32(static_cast<std::uint32_t>(mesh.vertices.size())); w.U32(static_cast<std::uint32_t>(mesh.indices.size()));
            for (const auto& v : mesh.vertices)
            {
                for(auto j:v.joints)w.U32(j);w.Floats(v.weights);w.Floats(v.position); w.Floats(v.normal); w.Floats(v.tangent); w.Floats(v.uv); w.Floats(v.color);
            }
            for (auto index : mesh.indices) w.U32(index);w.U32(mesh.morphNode);w.U32(static_cast<std::uint32_t>(mesh.morphs.size()));for(auto& m:mesh.morphs){w.String(m.name);w.F32(m.weight);for(auto& v:m.positions)w.Floats(v);for(auto& v:m.normals)w.Floats(v);}
        }
        for (const auto& m : asset.materials)
        {
            w.String(m.name); w.Floats(m.baseColor); w.Floats(m.uvScale);
            w.F32(m.roughness); w.F32(m.metallic); w.F32(m.normalStrength); w.F32(m.alphaCutoff);
            w.F32(m.indexOfRefraction); w.F32(m.transmission); w.F32(m.thickness);
            w.U32((m.alphaMasked ? 1u : 0u) | (m.doubleSided ? 2u : 0u) | (m.glass ? 4u : 0u) | (m.alphaBlend ? 8u : 0u));
            w.String(m.albedoTexture); w.String(m.normalTexture); w.String(m.roughnessTexture); w.String(m.metallicTexture);w.U32(m.characterType);w.F32(m.scatter);w.F32(m.wetness);w.F32(m.anisotropy);
            w.Floats(m.emissive); w.F32(m.emissiveStrength); w.String(m.emissiveTexture); w.String(m.occlusionTexture); w.F32(m.occlusionStrength);
            w.F32(m.clearcoat); w.F32(m.clearcoatRoughness); w.Floats(m.sheenColor); w.F32(m.sheenRoughness);
            w.String(m.heightTexture); w.F32(m.heightScale);
            w.String(m.coatTexture); w.String(m.sheenTexture); w.String(m.anisotropyTexture); w.F32(m.anisotropyStrength); w.F32(m.anisotropyRotation); w.U32(m.coatNormal ? 1u : 0u);
        }
        for (const auto& o : asset.objects)
        {
            w.String(o.name); w.U32(o.mesh); w.U32(o.material);
            w.Floats(o.position); w.Floats(o.rotation); w.Floats(o.scale); w.U32(o.castsShadow ? 1 : 0);
        }
        w.U32(static_cast<std::uint32_t>(asset.bones.size()));w.U32(static_cast<std::uint32_t>(asset.clips.size()));
        for(auto& b:asset.bones){w.String(b.name);w.U32(static_cast<std::uint32_t>(b.parent+1));w.Floats(b.position);w.Floats(b.rotation);w.Floats(b.scale);w.Floats(b.inverseBind);}
        for(auto& c:asset.clips){w.String(c.name);w.F32(c.duration);w.U32(static_cast<std::uint32_t>(c.tracks.size()));for(auto& t:c.tracks){w.U32(t.bone);w.U32(t.channel);w.U32(t.step?1:0);w.U32(static_cast<std::uint32_t>(t.keys.size()));for(auto& k:t.keys){w.F32(k.time);for(unsigned component=0;component<(t.channel==3?MaxMorphTargets:4);++component)w.F32(k.value[component]);}}}
        const auto size = static_cast<std::uint32_t>(w.bytes.size());
        for (int i = 0; i < 4; ++i) w.bytes[8 + i] = static_cast<unsigned char>(size >> (i * 8));
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        Require(static_cast<bool>(file), "cannot open output file");
        file.write(reinterpret_cast<const char*>(w.bytes.data()), static_cast<std::streamsize>(w.bytes.size()));
        file.close(); Require(static_cast<bool>(file), "file write failed");
    }

    ModelAsset E999File::Load(const std::filesystem::path& path)
    {
        if (IsTerrainFile(path)) return TerrainModel(*LoadTerrain(path));
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        Require(static_cast<bool>(file), "cannot open input file");
        const auto size = file.tellg();
        Require(size >= 32 && size <= static_cast<std::streamoff>(MaxFileBytes), "invalid file size");
        std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
        file.seekg(0); file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        Require(static_cast<bool>(file), "file read failed");
        Reader r{bytes};
        Require(r.U32() == 0x39393945, "invalid magic");
        const auto version=r.U32();Require(version>=1&&version<=Version, "unsupported version");
        Require(r.U32() == bytes.size() && r.U32() == 0, "file length mismatch");
        const auto meshes = r.U32(), materials = r.U32(), objects = r.U32();
        Require(r.U32() == 0, "unsupported header flags");
        Require(meshes <= MaxRecords && materials <= MaxRecords && objects <= MaxRecords, "record count limit exceeded");
        ModelAsset asset;
        for (std::uint32_t i = 0; i < meshes; ++i)
        {
            AssetMesh mesh; mesh.name = r.String();
            const auto vertices = r.U32(), indices = r.U32();
            Require(vertices > 0 && vertices <= MaxMeshVertices && indices > 0 && indices <= MaxMeshIndices && indices % 3 == 0, "invalid mesh counts");
            Require(static_cast<std::uint64_t>(vertices) * (version>=2?96:64) + static_cast<std::uint64_t>(indices) * 4 <= bytes.size() - r.cursor, "truncated mesh");
            mesh.vertices.resize(vertices); mesh.indices.resize(indices);
            for (auto& v : mesh.vertices)
            {
                if(version>=2){for(auto& j:v.joints)j=r.U32();r.Floats(v.weights);}r.Floats(v.position); r.Floats(v.normal); r.Floats(v.tangent); r.Floats(v.uv); r.Floats(v.color);if(version<7)v.tangent[3]=0;
            }
            for (auto& index : mesh.indices) index = r.U32();if(version>=3){mesh.morphNode=r.U32();auto count=r.U32();Require(count<=(version>=4?MaxMorphTargets:4),"invalid morph count");for(unsigned j=0;j<count;++j){AssetMorph m;m.name=r.String();m.weight=r.F32();Require(std::uint64_t(vertices)*24<=bytes.size()-r.cursor,"truncated morph deltas");m.positions.resize(vertices);m.normals.resize(vertices);for(auto& v:m.positions)r.Floats(v);for(auto& v:m.normals)r.Floats(v);mesh.morphs.push_back(std::move(m));}}
            asset.meshes.push_back(std::move(mesh));
        }
        for (std::uint32_t i = 0; i < materials; ++i)
        {
            AssetMaterial m; m.name = r.String(); r.Floats(m.baseColor); r.Floats(m.uvScale);
            m.roughness = r.F32(); m.metallic = r.F32(); m.normalStrength = r.F32(); m.alphaCutoff = r.F32();
            m.indexOfRefraction = r.F32(); m.transmission = r.F32(); m.thickness = r.F32();
            const auto flags = r.U32(); Require((flags & ~15u) == 0, "unsupported material flags");
            m.alphaMasked = (flags & 1) != 0; m.doubleSided = (flags & 2) != 0; m.glass = (flags & 4) != 0; m.alphaBlend = (flags & 8) != 0;
            m.albedoTexture = r.String(); m.normalTexture = r.String(); m.roughnessTexture = r.String(); m.metallicTexture = r.String();if(version>=3){m.characterType=r.U32();m.scatter=r.F32();m.wetness=r.F32();m.anisotropy=r.F32();}
            if(version>=5){r.Floats(m.emissive);m.emissiveStrength=r.F32();m.emissiveTexture=r.String();m.occlusionTexture=r.String();m.occlusionStrength=r.F32();}
            if(version>=6){m.clearcoat=r.F32();m.clearcoatRoughness=r.F32();r.Floats(m.sheenColor);m.sheenRoughness=r.F32();}
            if(version>=8){m.heightTexture=r.String();m.heightScale=r.F32();}
            if(version>=9){m.coatTexture=r.String();m.sheenTexture=r.String();m.anisotropyTexture=r.String();m.anisotropyStrength=r.F32();m.anisotropyRotation=r.F32();}if(version>=10){const auto coatNormal=r.U32();Require(coatNormal<=1,"coat normal flag not 0/1");m.coatNormal=coatNormal==1;}
            asset.materials.push_back(std::move(m));
        }
        for (std::uint32_t i = 0; i < objects; ++i)
        {
            AssetObject o; o.name = r.String(); o.mesh = r.U32(); o.material = r.U32();
            r.Floats(o.position); r.Floats(o.rotation); r.Floats(o.scale);
            const auto flags = r.U32(); Require(flags <= 1, "unsupported object flags"); o.castsShadow = flags != 0;
            asset.objects.push_back(std::move(o));
        }
        if(version>=2){auto bones=r.U32(),clips=r.U32();Require(bones<=256&&clips<=128,"skeleton limits exceeded (256 bones, 128 clips)");for(unsigned i=0;i<bones;++i){AssetBone b;b.name=r.String();auto parent=r.U32();Require(parent<=i,"invalid bone parent");b.parent=int(parent)-1;r.Floats(b.position);r.Floats(b.rotation);r.Floats(b.scale);r.Floats(b.inverseBind);asset.bones.push_back(b);}for(unsigned i=0;i<clips;++i){AssetClip c;c.name=r.String();c.duration=r.F32();auto count=r.U32();Require(count<=384,"too many animation tracks");for(unsigned j=0;j<count;++j){AssetTrack t;t.bone=r.U32();t.channel=r.U32();auto step=r.U32();Require(step<=1,"invalid interpolation flag");t.step=step!=0;auto keys=r.U32();Require(keys>0&&keys<=10000&&std::uint64_t(keys)*(version>=4&&t.channel==3?4+MaxMorphTargets*4:20)<=bytes.size()-r.cursor,"invalid animation keys");for(unsigned k=0;k<keys;++k){AssetKey key;key.time=r.F32();for(unsigned component=0;component<(version>=4&&t.channel==3?MaxMorphTargets:4);++component)key.value[component]=r.F32();t.keys.push_back(key);}c.tracks.push_back(std::move(t));}asset.clips.push_back(std::move(c));}}
        Require(r.cursor == bytes.size(), "unexpected trailing data");
        Validate(asset);
        return asset;
    }
}
