#include "ModelLoader.h"
#include "E999File.h"
#include "HairCurves.h"
#include "AutoLod.h"
#include <cstddef>
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/resources/TextureStreamer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/core/Parallel.h"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <deque>
#include <future>
#include <map>
#include <optional>
#include <set>
#include <thread>
#include <tuple>
#include <utility>
#include <cmath>

namespace e999
{
    namespace
    {
        float Linear(std::uint8_t value) { float v = value / 255.f; return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f); }
        std::uint8_t Srgb(float v) { v = std::clamp(v, 0.f, 1.f); return std::uint8_t(std::lround((v <= .0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - .055f) * 255)); }
        // Terrain layers load synchronously (they are few and always visible). The macro map
        // (splat x layer mean colours, at most 1024 square) is what raster and distant views use.
        void LoadTerrainMaterial(const GraphicsDevice& device, GraphicsContext& context, const std::filesystem::path& directory, const AssetMaterial& source, Material& material)
        {
            const auto file = [&](const std::string& path) { return directory / std::filesystem::u8path(path); };
            material.terrain = true; material.textureRequests = {}; material.uvScale = { 1, 1 };
            material.terrainAspect = source.terrainSize[1] / source.terrainSize[0];
            std::array<std::array<float, 3>, 4> means{};
            for (unsigned i = 0; i < 4 && !source.layerAlbedo[i].empty(); ++i)
            {
                material.terrainLayers = i + 1;
                const auto image = ImageData::Load(file(source.layerAlbedo[i]));
                double sum[3]{}; const size_t pixels = size_t(image.width) * image.height;
                for (size_t p = 0; p < pixels; ++p) for (int c = 0; c < 3; ++c) sum[c] += Linear(image.pixels[p * 4 + c]);
                for (int c = 0; c < 3; ++c) means[i][c] = float(sum[c] / double(pixels));
                material.terrainAlbedo[i] = Texture::LoadFromFile(device, context, file(source.layerAlbedo[i]), TextureColorSpace::SRGB);
                if (!source.layerNormal[i].empty()) material.terrainNormal[i] = Texture::LoadFromFile(device, context, file(source.layerNormal[i]), TextureColorSpace::Linear);
                material.terrainRepeats[i] = source.terrainSize[0] / source.layerMeters[i]; material.terrainRoughness[i] = source.layerRoughness[i];
            }
            if (!material.terrainLayers) { material.terrain = false; return; }
            ImageData splat{ 1, 1, { 255, 0, 0, 0 } };
            if (!source.splatTexture.empty()) { splat = ImageData::Load(file(source.splatTexture)); material.terrainSplat = Texture::LoadFromFile(device, context, file(source.splatTexture), TextureColorSpace::Linear); }
            const std::uint32_t width = std::min(splat.width, 1024u), height = std::min(splat.height, 1024u);
            std::vector<std::uint8_t> macro(size_t(width) * height * 4, 255);
            for (std::uint32_t y = 0; y < height; ++y) for (std::uint32_t x = 0; x < width; ++x)
            {
                const auto* w = &splat.pixels[(size_t(y * splat.height / height) * splat.width + x * splat.width / width) * 4];
                float weights[4]{}, total = 0;
                for (unsigned i = 0; i < material.terrainLayers; ++i) total += weights[i] = w[i] / 255.f;
                if (total < 1e-4f) { weights[0] = 1; total = 1; }
                for (int c = 0; c < 3; ++c) { float value = 0; for (unsigned i = 0; i < material.terrainLayers; ++i) value += weights[i] * means[i][c]; macro[(size_t(y) * width + x) * 4 + c] = Srgb(value / total); }
            }
            material.albedoTexture = std::make_shared<Texture>(device, context, width, height, macro, TextureColorSpace::SRGB);
            material.normalTexture = material.roughnessTexture = material.metallicTexture = material.emissiveTexture = material.occlusionTexture = {};
        }
    }

    // E999_FRAME_PROFILE: seconds per model loading stage (huge levels).
    static void LoadTiming(const char* stage,std::chrono::steady_clock::time_point start,size_t count){static const bool on=[]{wchar_t v[4]{};return GetEnvironmentVariableW(L"E999_FRAME_PROFILE",v,4)>0&&v[0]!=L'0';}();if(on)std::cout<<"[model] "<<stage<<' '<<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<<" s ("<<count<<" meshes)\n"<<std::flush;}
    Scene ModelLoader::Load(const GraphicsDevice& device, GraphicsContext& context,
        const std::filesystem::path& path, TextureStreamer* streamer)
    {
        return Build(device, context, path, Read(path), streamer);
    }

    ModelSource ModelLoader::Read(const std::filesystem::path& path)
    {
        const auto readStart=std::chrono::steady_clock::now();ModelSource source{ E999File::Load(path), {} };LoadTiming("read",readStart,source.asset.meshes.size());
        const auto& asset = source.asset;
        const auto curveSource=HairCurveSidecar(path);
        if(std::filesystem::is_regular_file(curveSource)){
            if(asset.meshes.size()!=1||asset.materials.size()!=1||asset.materials[0].characterType!=3||!asset.bones.empty()||!asset.meshes[0].morphs.empty())throw std::runtime_error("Curve companion requires a single unskinned hair mesh.");
            source.curves=ReadHairCurveData(curveSource);
        }
        return source;
    }

    Scene ModelLoader::Build(const GraphicsDevice& device, GraphicsContext& context,
        const std::filesystem::path& path, const ModelSource& model, TextureStreamer* streamer)
    {
        const auto& asset = model.asset;
        auto skeleton=asset.bones.empty()?std::shared_ptr<SkeletonPose>{}:std::make_shared<SkeletonPose>(std::make_shared<ModelAsset>(asset));
        const auto directory = std::filesystem::absolute(path).parent_path();
        const auto& nativeCurves = model.curves;
        std::vector<std::shared_ptr<const Mesh>> meshes;
        // One GPU submission per 256 MiB instead of one wait per buffer (thousands of meshes in a level).
        const auto meshStart=std::chrono::steady_clock::now();
        // Vertex conversion and triangle ordering run on every core; GPU buffers are then created in order.
        std::vector<std::vector<MeshVertex>> converted(asset.meshes.size());std::vector<std::vector<AutoLodLevel>> autoLods(asset.meshes.size());std::vector<std::vector<MeshLod>> meshLods(asset.meshes.size());std::vector<std::vector<std::uint32_t>> reordered(asset.meshes.size());
        ParallelChunks(asset.meshes.size(),16,[&](size_t begin,size_t end,size_t){for(size_t m=begin;m<end;++m){
            const auto& source=asset.meshes[m];auto& vertices=converted[m];vertices.reserve(source.vertices.size());
            for (const auto& input : source.vertices)
            {
                MeshVertex vertex{};
                std::copy(input.position.begin(), input.position.end(), vertex.position);
                std::copy(input.normal.begin(), input.normal.end(), vertex.normal);
                std::copy(input.color.begin(), input.color.end(), vertex.color);
                std::copy(input.uv.begin(), input.uv.end(), vertex.uv);std::copy(input.joints.begin(),input.joints.end(),vertex.joints);std::copy(input.weights.begin(),input.weights.end(),vertex.weights);std::copy(input.tangent.begin(),input.tangent.end(),vertex.tangent);
                vertices.push_back(vertex);
            }
            // Large static meshes: spatially ordered triangles for per-cluster raster culling (same triangles for RT).
            const bool staticMesh=!skeleton&&source.morphs.empty()&&nativeCurves.endpoints.empty();
            if(staticMesh&&source.indices.size()/3>=2*Mesh::ClusterTriangles){reordered[m]=source.indices;SpatialTriangleOrder(vertices,reordered[m]);}
            // Automatic raster LODs (index lists over the same vertices) for static meshes.
            if(staticMesh&&!vertices.empty()){const auto& indices=reordered[m].empty()?source.indices:reordered[m];
                autoLods[m]=BuildAutoLods(vertices.data(),vertices.size(),sizeof(MeshVertex),offsetof(MeshVertex,position),offsetof(MeshVertex,normal),indices);}
        }});
        LoadTiming("convert+lod",meshStart,meshes.size());
        {std::optional<D3D12CommandContext::UploadBatch> batch;if(context.Backend()==GraphicsBackend::D3D12)batch.emplace(D3D12CommandContext::From(context));
        for (size_t m=0;m<asset.meshes.size();++m)
        {
            const auto& source=asset.meshes[m];auto vertices=std::move(converted[m]);const auto& ordered=reordered[m];
            const bool staticMesh=!skeleton&&source.morphs.empty()&&nativeCurves.endpoints.empty();
            const auto& indices=ordered.empty()?source.indices:ordered;
            std::vector<std::vector<std::uint32_t>> lodIndices;for(auto& level:autoLods[m])lodIndices.push_back(std::move(level.indices));
            auto mesh=std::make_shared<Mesh>(device,context,vertices,indices,lodIndices);if(skeleton){auto bounds=vertices;for(size_t i=0;i<bounds.size();++i){auto position=SkinPosition(source.vertices[i],*skeleton);std::copy(position.begin(),position.end(),bounds[i].position);}mesh->SetBounds(bounds);}if(!source.morphs.empty()){std::vector<MorphVertex> morphVertices(vertices.size());for(size_t i=0;i<vertices.size();++i)for(size_t j=0;j<source.morphs.size();++j){std::copy(source.morphs[j].positions[i].begin(),source.morphs[j].positions[i].end(),morphVertices[i].position[j]);std::copy(source.morphs[j].normals[i].begin(),source.morphs[j].normals[i].end(),morphVertices[i].normal[j]);}mesh->SetMorphs(device,context,morphVertices);}
            if(!nativeCurves.endpoints.empty()&&device.Backend()==GraphicsBackend::D3D12){
                std::vector<MeshVertex> endpoints(nativeCurves.endpoints.size());
                for(std::size_t segment=0;segment<endpoints.size()/2;++segment){const auto& a=nativeCurves.endpoints[segment*2];const auto& b=nativeCurves.endpoints[segment*2+1];float length=0;for(unsigned axis=0;axis<3;++axis)length+=(b.position[axis]-a.position[axis])*(b.position[axis]-a.position[axis]);length=std::sqrt(length);
                    for(unsigned end=0;end<2;++end){auto& endpoint=endpoints[segment*2+end];const auto& original=nativeCurves.endpoints[segment*2+end];std::copy(original.position.begin(),original.position.end(),endpoint.position);for(unsigned axis=0;axis<3;++axis)endpoint.normal[axis]=(b.position[axis]-a.position[axis])/length;endpoint.color[0]=endpoint.color[1]=endpoint.color[2]=endpoint.color[3]=1;endpoint.uv[0]=float(end);endpoint.uv[1]=original.radius;}
                }
                mesh->SetNativeCurveVertices(D3D12Device::From(device),D3D12CommandContext::From(context),endpoints);
            }
            for(size_t level=0,first=indices.size();level<lodIndices.size();first+=lodIndices[level++].size())
                meshLods[m].push_back({std::make_shared<Mesh>(*mesh,vertices,lodIndices[level],static_cast<UINT>(first)),autoLods[m][level].maximumPixelDiameter});
            autoLods[m].clear();autoLods[m].shrink_to_fit();
            // Static meshes large enough for RT cluster LOD keep a CPU copy (built on demand by the RT scene).
            if(staticMesh&&indices.size()/3>=Mesh::LodMinimumTriangles)mesh->SetSourceData(std::make_shared<std::vector<MeshVertex>>(std::move(vertices)),std::make_shared<std::vector<std::uint32_t>>(indices));
            meshes.push_back(mesh);
        }
        }
        LoadTiming("meshes",meshStart,meshes.size());
        using TextureKey = std::tuple<std::string, TextureColorSpace, float>;
        std::map<TextureKey, std::shared_ptr<const Texture>> textures;
        // Synchronous textures (all of them without a streamer, alpha-tested albedo with one) decode in
        // parallel; uploads stay on this thread, in order, with a bounded number of decoded images alive.
        {
            std::vector<TextureKey> synchronous;std::set<TextureKey> seen;
            const auto want=[&](const std::string& relativePath,TextureColorSpace space,float cutoff)
            {
                if(relativePath.empty()||(streamer&&cutoff<=0))return;
                const TextureKey key{relativePath,space,cutoff};
                if(!seen.insert(key).second)return;
                if(streamer&&streamer->Find({directory/std::filesystem::u8path(relativePath),space,cutoff}))return;
                synchronous.push_back(key);
            };
            for(const auto& source:asset.materials)
            {
                want(source.albedoTexture,TextureColorSpace::SRGB,source.alphaMasked?source.alphaCutoff:0.0f);
                want(source.normalTexture,TextureColorSpace::Linear,0);want(source.roughnessTexture,TextureColorSpace::Linear,0);
                want(source.metallicTexture,TextureColorSpace::Linear,0);want(source.emissiveTexture,TextureColorSpace::SRGB,0);
                want(source.occlusionTexture,TextureColorSpace::Linear,0);want(source.heightTexture,TextureColorSpace::Linear,0);want(source.coatTexture,TextureColorSpace::Linear,0);want(source.sheenTexture,TextureColorSpace::Linear,0);want(source.anisotropyTexture,TextureColorSpace::Linear,0);
            }
            const size_t workers=std::clamp<size_t>(std::thread::hardware_concurrency(),2,16)-1,window=workers*2;
            std::deque<std::future<std::shared_ptr<TextureData>>> decoding;size_t next=0;
            const auto launch=[&]{const auto& [relativePath,space,cutoff]=synchronous[next++];const auto path=directory/std::filesystem::u8path(relativePath);
                decoding.push_back(std::async(std::launch::async,[path,space=space,cutoff=cutoff]{return Texture::Decode(path,space,cutoff);}));};
            for(size_t done=0;done<synchronous.size();++done)
            {
                while(next<synchronous.size()&&decoding.size()<window)launch();
                auto data=decoding.front().get();decoding.pop_front();
                const auto& key=synchronous[done];const auto& [relativePath,space,cutoff]=key;
                std::shared_ptr<const Texture> texture=Texture::Create(device,context,*data);data.reset();
                if(streamer)texture=streamer->Adopt({directory/std::filesystem::u8path(relativePath),space,cutoff},std::move(texture));
                textures.emplace(key,std::move(texture));
            }
        }
        const auto loadTexture = [&](const std::string& relativePath, TextureColorSpace space, float cutoff = 0.0f)
            -> std::shared_ptr<const Texture>
        {
            if (relativePath.empty()) return {};
            const TextureKey key{ relativePath, space, cutoff };
            const auto found = textures.find(key);
            if (found != textures.end()) return found->second;
            const TextureRequest request{ directory / std::filesystem::u8path(relativePath), space, cutoff };
            std::shared_ptr<const Texture> texture;
            // Alpha-tested albedo stays synchronous: OMM bakes from it when the BLAS is built.
            if (!streamer) texture = Texture::LoadFromFile(device, context, request.path, space, cutoff);
            else if (cutoff > 0) texture = streamer->Load(device, context, request);
            else if (!(texture = streamer->Find(request))) { streamer->Request(request); return {}; }
            textures.emplace(key, texture);
            return texture;
        };
        const auto sourceRequest = [&](const std::string& relativePath, TextureColorSpace space, float cutoff = 0.0f)
        {
            return relativePath.empty() ? TextureRequest{} : TextureRequest{ directory / std::filesystem::u8path(relativePath), space, cutoff };
        };
        std::vector<Material> materials;
        for (const auto& source : asset.materials)
        {
            Material material;material.name=source.name;material.characterType=source.characterType;material.scatter=source.scatter;material.wetness=source.wetness;material.anisotropy=source.anisotropy;
            if(source.characterType==1){material.subsurfaceStrength=source.scatter;material.subsurfaceColor={1,.45f,.3f};}
            material.baseColor = { source.baseColor[0], source.baseColor[1], source.baseColor[2], source.baseColor[3] };
            material.uvScale = { source.uvScale[0], source.uvScale[1] };
            material.roughness = source.roughness;
            material.metallic = source.metallic;
            material.normalStrength = source.normalStrength;
            material.alphaCutoff = source.alphaCutoff;
            material.alphaMasked = source.alphaMasked;
            material.alphaBlend = source.alphaBlend;
            material.doubleSided = source.doubleSided;
            material.glass = source.glass;
            material.indexOfRefraction = source.indexOfRefraction;
            material.transmission = source.transmission;
            material.thickness = source.thickness;
            material.albedoTexture = loadTexture(source.albedoTexture, TextureColorSpace::SRGB,
                source.alphaMasked ? source.alphaCutoff : 0.0f);
            material.normalTexture = loadTexture(source.normalTexture, TextureColorSpace::Linear);
            material.roughnessTexture = loadTexture(source.roughnessTexture, TextureColorSpace::Linear);
            material.metallicTexture = loadTexture(source.metallicTexture, TextureColorSpace::Linear);
            material.emissiveColor = { source.emissive[0] * source.emissiveStrength, source.emissive[1] * source.emissiveStrength, source.emissive[2] * source.emissiveStrength };
            material.emissiveTexture = loadTexture(source.emissiveTexture, TextureColorSpace::SRGB);
            material.occlusionTexture = loadTexture(source.occlusionTexture, TextureColorSpace::Linear);
            material.occlusionStrength = source.occlusionStrength;
            // Parallax occlusion mapping (raster and RT) from the converter's height map; 0 scale keeps it off.
            material.heightTexture = loadTexture(source.heightTexture, TextureColorSpace::Linear); material.heightScale = source.heightTexture.empty() ? 0.0f : source.heightScale;
            material.clearcoat = source.clearcoat; material.clearcoatRoughness = source.clearcoatRoughness;
            material.sheenColor = { source.sheenColor[0], source.sheenColor[1], source.sheenColor[2] }; material.sheenRoughness = source.sheenRoughness;
            material.coatTexture = loadTexture(source.coatTexture, TextureColorSpace::Linear); material.sheenTexture = loadTexture(source.sheenTexture, TextureColorSpace::Linear); material.anisotropyTexture = loadTexture(source.anisotropyTexture, TextureColorSpace::Linear);
            material.anisotropyStrength = source.anisotropyStrength; material.anisotropyRotation = source.anisotropyRotation; material.coatNormal = source.coatNormal && !source.coatTexture.empty();
            material.textureRequests = { sourceRequest(source.albedoTexture, TextureColorSpace::SRGB, source.alphaMasked ? source.alphaCutoff : 0.0f),
                sourceRequest(source.normalTexture, TextureColorSpace::Linear), sourceRequest(source.roughnessTexture, TextureColorSpace::Linear),
                sourceRequest(source.metallicTexture, TextureColorSpace::Linear), sourceRequest(source.emissiveTexture, TextureColorSpace::SRGB),
                sourceRequest(source.occlusionTexture, TextureColorSpace::Linear), sourceRequest(source.heightTexture, TextureColorSpace::Linear),
                sourceRequest(source.coatTexture, TextureColorSpace::Linear), sourceRequest(source.sheenTexture, TextureColorSpace::Linear), sourceRequest(source.anisotropyTexture, TextureColorSpace::Linear) };
            if (source.terrain) LoadTerrainMaterial(device, context, directory, source, material);
            materials.push_back(std::move(material));
        }
        Scene scene;
        for (const auto& source : asset.objects)
        {
            SceneObject object;object.skeleton=skeleton;
            object.mesh = meshes.at(source.mesh);auto& meshSource=asset.meshes.at(source.mesh);object.morphNode=meshSource.morphNode;for(size_t i=0;i<meshSource.morphs.size();++i){object.morphNames[i]=meshSource.morphs[i].name;object.morphDefaults[i]=meshSource.morphs[i].weight;}
            object.material = materials.at(source.material);
            // Alpha-tested and see-through surfaces keep full detail (simplified cut-out edges shimmer).
            if(!object.skeleton&&!object.material.alphaMasked&&!object.material.Transparent())object.lods=meshLods.at(source.mesh);
            object.transform.position = { source.position[0], source.position[1], source.position[2] };
            object.transform.rotation = { source.rotation[0], source.rotation[1], source.rotation[2] };
            object.transform.scale = { source.scale[0], source.scale[1], source.scale[2] };
            object.castsShadow = source.castsShadow;
            scene.Add(std::move(object));
        }
        return scene;
    }
}
