#include "Tools/E999Converter/Converter.h"
#include "Tools/E999Converter/ImageCodec.h"
#include "Engine/assets/E999File.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include <fstream>
#include <iostream>
#include <sstream>
#include <iterator>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace fs = std::filesystem;
using Bytes = std::vector<unsigned char>;
void Check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
template<class F> void Reject(F f)
{
    bool failed = false;
    try { f(); } catch (const std::exception&) { failed = true; }
    Check(failed, "Expected rejection");
}
void U32(Bytes& bytes, std::uint32_t value)
{
    for (int i=0;i<4;++i) bytes.push_back(static_cast<unsigned char>(value >> (8*i)));
}
void F32(Bytes& bytes, float value)
{
    std::uint32_t bits; std::memcpy(&bits, &value, 4); U32(bytes, bits);
}
Bytes Read(const fs::path& path)
{
    std::ifstream f(path, std::ios::binary);
    Check(static_cast<bool>(f), "Read failed");
    return Bytes(std::istreambuf_iterator<char>(f), {});
}
void Write(const fs::path& path, const Bytes& bytes)
{
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    f.close(); Check(static_cast<bool>(f), "Write failed");
}
void Glb(const fs::path& path, std::string json, Bytes bin)
{
    while (json.size()%4) json += ' ';
    while (bin.size()%4) bin.push_back(0);
    Bytes bytes;
    U32(bytes, 0x46546c67); U32(bytes,2); U32(bytes, static_cast<std::uint32_t>(28+json.size()+bin.size()));
    U32(bytes, static_cast<std::uint32_t>(json.size())); U32(bytes, 0x4e4f534a);
    bytes.insert(bytes.end(), json.begin(), json.end());
    U32(bytes, static_cast<std::uint32_t>(bin.size())); U32(bytes, 0x004e4942);
    bytes.insert(bytes.end(), bin.begin(), bin.end()); Write(path, bytes);
}
std::string Replace(std::string text, const std::string& from, const std::string& to)
{
    const auto at = text.find(from); Check(at != std::string::npos, "Fixture replacement failed");
    text.replace(at, from.size(), to); return text;
}
std::string Json(std::size_t vertexCount, std::size_t indexCount, std::size_t imageSize)
{
    const auto vb = vertexCount*32;
    const auto ib = indexCount*2;
    const auto imageOffset = (vb+ib+3)&~std::size_t(3);
    std::ostringstream s;
    s << R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":)" << imageOffset+imageSize << R"(}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":)" << vb
        << R"(,"byteStride":32},{"buffer":0,"byteOffset":)" << vb << R"(,"byteLength":)" << ib << R"(},{"buffer":0,"byteOffset":)" << imageOffset << R"(,"byteLength":)" << imageSize
        << R"(}],"accessors":[{"bufferView":0,"byteOffset":0,"componentType":5126,"count":)" << vertexCount << R"(,"type":"VEC3"},{"bufferView":0,"byteOffset":12,"componentType":5126,"count":)" << vertexCount
        << R"(,"type":"VEC3"},{"bufferView":0,"byteOffset":24,"componentType":5126,"count":)" << vertexCount << R"(,"type":"VEC2"},{"bufferView":1,"componentType":5123,"count":)" << indexCount
        << R"(,"type":"SCALAR"}],"images":[{"bufferView":2,"mimeType":"image/png"}],"textures":[{"source":0}],"materials":[{"name":"TestPBR","pbrMetallicRoughness":{"baseColorFactor":[0.8,0.6,0.4,1],"roughnessFactor":0.8,"metallicFactor":0.6,"baseColorTexture":{"index":0},"metallicRoughnessTexture":{"index":0}},"normalTexture":{"index":0,"scale":0.4},"alphaMode":"MASK","alphaCutoff":0.3,"doubleSided":true}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3,"material":0}]}],"nodes":[{"translation":[1,2,3],"children":[1,2]},{"name":"Normal","mesh":0,"scale":[2,3,4]},{"name":"Mirrored","mesh":0,"scale":[-2,3,4]}],"scenes":[{"nodes":[0]}],"scene":0})";
    return s.str();
}
int main(int argc, char** argv)
{
    try
    {
        Check(argc==2, "Need output directory");
        fs::path parent=argv[1]; fs::create_directories(parent);
        fs::path directory;
        for (unsigned i=0;;++i)
        {
            directory=parent / ("run_"+std::to_string(i));
            if (fs::create_directory(directory)) break;
        }
        const auto pngPath=directory / "pixel.png";
        e999::SavePng(pngPath, {1,1,{64,128,192,255}});
        const auto png=Read(pngPath);
        Bytes bin;
        const float vertices[][8]={{-1,-1,0,0,0,1,0,1},{1,-1,0,0,0,1,1,1},{0,1,0,0,0,1,.5f,0}};
        for (const auto& vertex:vertices) for(float value:vertex) F32(bin,value);
        bin.insert(bin.end(), {0,0,1,0,2,0,0,0}); bin.insert(bin.end(),png.begin(),png.end());
        const auto json=Json(3,3,png.size());
        const auto input=directory / L"원본.glb";
        const auto output=directory / L"변환.E999";
        Glb(input,json,bin);
        const auto result=e999::ConvertGlb(input,output);
        Check(result.meshes==2 && result.objects==2 && result.materials==1,"Wrong scene counts");
        const auto asset=e999::E999File::Load(output);
        Check(asset.meshes[0].vertices[0].position==std::array<float,3>{-1,-1,-3}, "Hierarchy or handedness failed");
        Check(asset.meshes[1].vertices[0].position==std::array<float,3>{3,-1,-3}, "Negative scale failed");
        Check(asset.meshes[0].indices==std::vector<std::uint32_t>{0,2,1}, "RH to LH winding failed");
        Check(asset.meshes[1].indices==std::vector<std::uint32_t>{0,1,2}, "Mirrored winding failed");
        Check(asset.meshes[0].vertices[0].normal[2]==-1, "Normal transformation failed");
        const auto& material=asset.materials[0];
        Check(material.alphaMasked && material.doubleSided && material.alphaCutoff==.3f && material.normalStrength==.4f
            && material.roughness==.8f && material.metallic==.6f, "Material factors failed");
        Check(material.albedoTexture==material.normalTexture,"Identical source texture not shared");
        Check(material.heightTexture.empty()&&material.heightScale==0,"Alpha-tested material got a parallax height map (or a 1x1 normal map made one)");
        const auto roughBytes=Read(directory / fs::u8path(material.roughnessTexture));
        const auto metalBytes=Read(directory / fs::u8path(material.metallicTexture));
        const auto rough=e999::DecodeImage(roughBytes.data(),roughBytes.size());
        const auto metal=e999::DecodeImage(metalBytes.data(),metalBytes.size());
        Check(rough.pixels==Bytes{128,128,128,255} && metal.pixels==Bytes{192,192,192,255}, "Packed G/B texture extraction failed");
        const auto before=Read(output);
        Reject([&]{e999::ConvertGlb(input,output);}); Check(Read(output)==before,"Existing output was modified");
        unsigned testId=0;
        const auto bad=[&](const std::string& altered, const Bytes& binary)
        {
            const auto path=directory/("bad_"+std::to_string(testId++)+".E999");
            Glb(input,altered,binary);
            Reject([&]{e999::ConvertGlb(input,path);}); Check(!fs::exists(path),"Rejected conversion wrote output");
        };
        // BLEND imports as alpha blending (cutoff 0.5 for shadows and RT).
        Glb(input,Replace(json,"\"alphaMode\":\"MASK\"","\"alphaMode\":\"BLEND\""),bin);
        {const auto path=directory/"blend.E999";e999::ConvertGlb(input,path);const auto blended=e999::E999File::Load(path).materials[0];
         Check(blended.alphaBlend&&!blended.alphaMasked&&blended.alphaCutoff==.5f,"BLEND did not import as alpha blending");}
        bad(Replace(json,"\"version\":\"2.0\"","\"version\":\"1.0\""),bin);
        // A zero-scale node (hidden object in an animated scene) is skipped with a warning; the rest converts.
        Glb(input,Replace(json,"\"scale\":[2,3,4]","\"scale\":[0,3,4]"),bin);
        {const auto hidden=e999::ConvertGlb(input,directory/"zeroscale.E999");Check(hidden.objects==1&&!hidden.warnings.empty(),"Zero-scale node was not skipped with a warning");}
        Glb(input,Replace(Replace(json,"\"scale\":[2,3,4]","\"scale\":[0,3,4]"),"\"scale\":[-2,3,4]","\"scale\":[0,3,4]"),bin);
        Reject([&]{e999::ConvertGlb(input,directory/"allhidden.E999");});
        // CAD exports (SOLIDWORKS extended reality): edge LINES parts are skipped with a warning, Draco names the exporter setting.
        Glb(input,Replace(json,"\"indices\":3,\"material\":0}]","\"indices\":3,\"material\":0},{\"attributes\":{\"POSITION\":0},\"mode\":1}]"),bin);
        {const auto cad=e999::ConvertGlb(input,directory/"cadlines.E999");Check(cad.objects==2&&std::any_of(cad.warnings.begin(),cad.warnings.end(),[](auto& w){return w.find("CAD edges")!=std::string::npos;}),"CAD edge lines were not skipped with a warning");}
        Glb(input,Replace(json,"\"asset\":{","\"extensionsUsed\":[\"KHR_draco_mesh_compression\"],\"extensionsRequired\":[\"KHR_draco_mesh_compression\"],\"asset\":{"),bin);
        {bool named=false;try{e999::ConvertGlb(input,directory/"draco.E999");}catch(const std::exception& e){named=std::string(e.what()).find("Draco compression off")!=std::string::npos;}Check(named,"Draco GLB error does not explain the exporter setting");}
        bad(Replace(json,"\"children\":[1,2]","\"children\":[0,1,2]"),bin);
        bad(Replace(json,"\"TEXCOORD_0\":2","\"TEXCOORD_1\":2"),bin);
        bad(Replace(json,"\"componentType\":5123","\"componentType\":5126"),bin);
        bad(Replace(json,"\"index\":0}","\"index\":0,\"texCoord\":1}"),bin);
        bad(Replace(json,"\"bufferView\":2,\"mimeType\":\"image/png\"","\"uri\":\"../outside.png\""),bin);
        auto corrupt=bin; corrupt[96]=255; bad(json,corrupt);
        Glb(input,json,bin); auto truncated=Read(input); truncated.pop_back(); Write(input,truncated);
        Reject([&]{e999::ConvertGlb(input,directory/"truncated.E999");});
        // KHR_materials_pbrSpecularGlossiness converts to metallic-roughness: dielectric grey and a gold metal.
        {auto specGloss=[&](const std::string& extension){Glb(input,Replace(json,"\"doubleSided\":true}","\"doubleSided\":true,\"extensions\":{\"KHR_materials_pbrSpecularGlossiness\":"+extension+"}}"),bin);
             static int run=0;const auto path=directory/("specgloss"+std::to_string(run++)+".E999");e999::ConvertGlb(input,path);return e999::E999File::Load(path).materials[0];};
         const auto grey=specGloss("{\"diffuseFactor\":[0.5,0.5,0.5,1],\"specularFactor\":[0.04,0.04,0.04],\"glossinessFactor\":0.25}");
         Check(grey.metallic<.02f&&std::abs(grey.roughness-.75f)<1e-4f&&std::abs(grey.baseColor[0]-.5f)<.01f&&grey.roughnessTexture.empty()&&grey.metallicTexture.empty(),"Dielectric spec-gloss conversion wrong");
         const auto gold=specGloss("{\"diffuseFactor\":[0,0,0,1],\"specularFactor\":[1.0,0.78,0.34],\"glossinessFactor\":1}");
         Check(gold.metallic>.95f&&gold.roughness<.01f&&std::abs(gold.baseColor[0]-1)<.03f&&std::abs(gold.baseColor[2]-.34f)<.05f,"Metal spec-gloss conversion wrong");}
        // Layer maps (E999 v9): clear coat R + coat roughness G, sheen colour (sRGB -> linear) + roughness A, anisotropy RGB.
        {Glb(input,Replace(json,"\"doubleSided\":true}","\"doubleSided\":true,\"extensions\":{\"KHR_materials_clearcoat\":{\"clearcoatFactor\":0.5,\"clearcoatTexture\":{\"index\":0},\"clearcoatRoughnessFactor\":0.4,\"clearcoatRoughnessTexture\":{\"index\":0}},"
             "\"KHR_materials_sheen\":{\"sheenColorFactor\":[1,0.5,0.25],\"sheenColorTexture\":{\"index\":0},\"sheenRoughnessFactor\":0.6,\"sheenRoughnessTexture\":{\"index\":0}},"
             "\"KHR_materials_anisotropy\":{\"anisotropyStrength\":0.8,\"anisotropyRotation\":0.3,\"anisotropyTexture\":{\"index\":0}}}}"),bin);
         const auto path=directory/"layers.E999";e999::ConvertGlb(input,path);const auto layered=e999::E999File::Load(path).materials[0];
         Check(layered.clearcoat==.5f&&std::abs(layered.clearcoatRoughness-.4f)<1e-6f&&layered.sheenColor[1]==.5f&&std::abs(layered.sheenRoughness-.6f)<1e-6f&&std::abs(layered.anisotropyStrength-.8f)<1e-6f&&std::abs(layered.anisotropyRotation-.3f)<1e-6f,"Layer factors not imported");
         auto pixel=[&](const std::string& relative){Check(!relative.empty(),"Layer map missing");const auto bytes=Read(directory/fs::u8path(relative));return e999::DecodeImage(bytes.data(),bytes.size()).pixels;};
         Check(pixel(layered.coatTexture)==Bytes{64,128,0,255},"Clear coat map not packed (R coat, G roughness)");
         const auto sheen=pixel(layered.sheenTexture);Check(std::abs(int(sheen[0])-13)<=1&&std::abs(int(sheen[1])-55)<=1&&std::abs(int(sheen[2])-134)<=1&&sheen[3]==255,"Sheen map not packed (linear RGB, A roughness)");
         Check(pixel(layered.anisotropyTexture)==Bytes{64,128,192,255},"Anisotropy map not imported");Check(!layered.coatNormal,"Coat normal flag set without a coat normal map");
         // v10: the clear coat normal map XY (scale 0.5 baked around 0.5) goes into the coat map BA.
         Glb(input,Replace(json,"\"doubleSided\":true}","\"doubleSided\":true,\"extensions\":{\"KHR_materials_clearcoat\":{\"clearcoatFactor\":1,\"clearcoatNormalTexture\":{\"index\":0,\"scale\":0.5}}}}"),bin);
         const auto coatedPath=directory/"coated.E999";e999::ConvertGlb(input,coatedPath);const auto coated=e999::E999File::Load(coatedPath).materials[0];Check(coated.coatNormal,"Coat normal flag missing");
         const auto coat=pixel(coated.coatTexture);Check(coat[0]==255&&coat[1]==255&&std::abs(int(coat[2])-96)<=1&&std::abs(int(coat[3])-128)<=1,"Clear coat normal not packed into BA");}
        // Displacement: an opaque material with a bumpy normal map gets a height map; --displace subdivides the mesh and moves
        // its vertices along the normal by (height - 0.5) x amount, and turns parallax off for that material.
        {e999::ConverterImage bumps;bumps.width=bumps.height=64;bumps.pixels.resize(64*64*4);
         for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x){const float k=6.2831853f*4/64,dx=std::cos(k*x)*std::sin(k*y)*k*2,dy=std::sin(k*x)*std::cos(k*y)*k*2,l=std::sqrt(dx*dx+dy*dy+1);
          const float n[3]={-dx/l,dy/l,1/l}; /* glTF: green points up (+v down the image) */for(int c=0;c<3;++c)bumps.pixels[(y*64+x)*4+c]=std::uint8_t((n[c]*.5f+.5f)*255+.5f);bumps.pixels[(y*64+x)*4+3]=255;}
         const auto bumpPath=directory/"bumps.png";e999::SavePng(bumpPath,bumps);const auto bumpPng=Read(bumpPath);
         Bytes bumpBin(bin.begin(),bin.end()-png.size());bumpBin.insert(bumpBin.end(),bumpPng.begin(),bumpPng.end());
         const auto opaque=Replace(Replace(Json(3,3,bumpPng.size()),"\"alphaMode\":\"MASK\",\"alphaCutoff\":0.3,",""),"\"scale\":0.4","\"scale\":1");
         Glb(input,opaque,bumpBin);const auto flatPath=directory/"relief_off.E999",reliefPath=directory/"relief_on.E999";
         e999::ConvertGlb(input,flatPath);e999::ConversionOptions relief;relief.displace=.1f;relief.subdivide=3;const auto displaced=e999::ConvertGlb(input,reliefPath,relief);
         const auto flat=e999::E999File::Load(flatPath),raised=e999::E999File::Load(reliefPath);
         Check(flat.materials[0].heightScale>0&&!flat.materials[0].heightTexture.empty(),"Bumpy opaque normal map produced no height map");
         Check(raised.materials[0].heightScale==0,"Displaced material kept its parallax");
         Check(raised.meshes[0].vertices.size()>flat.meshes[0].vertices.size()*8&&raised.meshes[0].indices.size()==flat.meshes[0].indices.size()*64,"Displacement did not subdivide the mesh");
         float lowest=1e9f,highest=-1e9f;for(const auto& v:raised.meshes[0].vertices){lowest=std::min(lowest,v.position[2]);highest=std::max(highest,v.position[2]);}
         Check(highest-lowest>.01f&&highest-lowest<=.1f+1e-4f,("Displacement relief "+std::to_string(highest-lowest)+" m outside 0.01..0.1").c_str());
         e999::ConversionOptions invalid;invalid.displace=-1;Reject([&]{e999::ConvertGlb(input,directory/"relief_bad.E999",invalid);});(void)displaced;}
        // KHR_texture_transform (Blender mapping nodes, Zero-Day): baked into the UVs, uv' = offset + R * (scale * uv).
        {auto transformed=[&](const std::string& baseColour,const std::string& others,bool required){std::string text=json;
             for(std::size_t at=0;(at=text.find("{\"index\":0",at))!=std::string::npos;at+=10){const bool base=text.compare(at-19,18,"\"baseColorTexture\"")==0;
                 text.insert(at+10,",\"extensions\":{\"KHR_texture_transform\":"+(base?baseColour:others)+"}");}
             if(required)text=Replace(text,"\"asset\":{\"version\":\"2.0\"}","\"asset\":{\"version\":\"2.0\"},\"extensionsUsed\":[\"KHR_texture_transform\"],\"extensionsRequired\":[\"KHR_texture_transform\"]");
             Glb(input,text,bin);static int run=0;const auto path=directory/("uvtransform"+std::to_string(run++)+".E999");const auto converted=e999::ConvertGlb(input,path);
             return std::make_pair(e999::E999File::Load(path).meshes[0].vertices,converted.warnings);};
         const auto closeUv=[](const std::array<float,2>& uv,float u,float v){return std::abs(uv[0]-u)<1e-5f&&std::abs(uv[1]-v)<1e-5f;};
         const std::string tiled="{\"offset\":[0.25,0.5],\"scale\":[2,3]}";
         const auto [scaled,scaledWarnings]=transformed(tiled,tiled,true);
         Check(closeUv(scaled[0].uv,.25f,3.5f)&&closeUv(scaled[1].uv,2.25f,3.5f)&&closeUv(scaled[2].uv,1.25f,.5f),"Texture transform offset / scale not baked into UVs");
         const std::string quarter="{\"rotation\":1.5707963}";const auto [rotated,rotatedWarnings]=transformed(quarter,quarter,false);
         Check(closeUv(rotated[0].uv,1,0)&&closeUv(rotated[1].uv,1,-1),"Texture transform rotation not baked into UVs");
         Check(std::abs(rotated[0].tangent[3])==1,"Rotated UVs lost their generated tangents");
         const auto [mixed,mixedWarnings]=transformed(tiled,"{\"scale\":[5,5]}",false);
         Check(closeUv(mixed[0].uv,.25f,3.5f)&&!mixedWarnings.empty(),"Mixed texture transforms did not use the base colour transform with a warning");}
        Glb(input,Replace(json,"\"NORMAL\":1,",""),bin);
        e999::ConvertGlb(input,directory/"flat.E999");
        Check(e999::E999File::Load(directory/"flat.E999").meshes[0].vertices[0].normal[2]==-1,"Flat normal generation failed");
        Glb(input,Replace(json,"\"indices\":3,",""),bin);
        e999::ConvertGlb(input,directory/"unindexed.E999");
        Glb(input,Replace(json,"\"scale\":[2,3,4]","\"matrix\":[2,0,0,0,1,3,0,0,0,0,4,0,0,0,0,1]"),bin);
        e999::ConvertGlb(input,directory/"shear.E999");
        // Errors name the Blender object (glTF node) that caused them.
        {Glb(input,Replace(json,"\"scale\":[2,3,4]","\"matrix\":[1,0,0,0.5,0,1,0,0,0,0,1,0,0,0,0,1]"),bin);std::string message;try{e999::ConvertGlb(input,directory/"named.E999");}catch(const std::exception& error){message=error.what();}
         Check(message.find("Object 'Normal'")==0&&message.find("affine")!=std::string::npos,("Converter errors must name the object: "+message).c_str());}
        Check(e999::E999File::Load(directory/"shear.E999").meshes[0].vertices[0].position[0]==-2,"Shear matrix was lost");
        auto slanted = bin;
        for (std::size_t i=0;i<3;++i)
        {
            Bytes n; F32(n,.70710678f); F32(n,0); F32(n,.70710678f);
            std::copy(n.begin(),n.end(),slanted.begin()+i*32+12);
        }
        Glb(input,json,slanted);
        e999::ConvertGlb(input,directory/"normals.E999");
        const auto normal=e999::E999File::Load(directory/"normals.E999").meshes[0].vertices[0].normal;
        Check(std::abs(normal[0]-.89442719f)<1e-5f && std::abs(normal[2]+.44721359f)<1e-5f,"Inverse transpose normal failed");
        Bytes wide(bin.begin(),bin.begin()+96);
        U32(wide,0);U32(wide,1);U32(wide,2);wide.insert(wide.end(),png.begin(),png.end());
        auto wideJson=Replace(json,"\"componentType\":5123","\"componentType\":5125");
        wideJson=Replace(wideJson,"\"byteLength\":6}","\"byteLength\":12}");
        wideJson=Replace(wideJson,"\"byteOffset\":104","\"byteOffset\":108");
        wideJson=Replace(wideJson,"\"byteLength\":"+std::to_string(bin.size()),"\"byteLength\":"+std::to_string(wide.size()));
        Glb(input,wideJson,wide);
        e999::ConvertGlb(input,directory/"uint32.E999");
        Check(e999::E999File::Load(directory/"uint32.E999").meshes[0].indices==std::vector<std::uint32_t>{0,2,1},"32-bit source indices failed");
        Bytes cube;
        for (const auto& v:e999::CubeMesh::Vertices)
        {
            for(float value:{v.position[0],v.position[1],-v.position[2],v.normal[0],v.normal[1],-v.normal[2],v.uv[0],v.uv[1]}) F32(cube,value);
        }
        for(std::size_t i=0;i<e999::CubeMesh::Indices.size();i+=3)
            for(auto index:{e999::CubeMesh::Indices[i],e999::CubeMesh::Indices[i+2],e999::CubeMesh::Indices[i+1]})
            {cube.push_back(static_cast<unsigned char>(index));cube.push_back(0);}
        cube.insert(cube.end(),png.begin(),png.end());
        auto cubeJson=Json(24,36,png.size());
        cubeJson=Replace(cubeJson,"\"translation\":[1,2,3]","\"translation\":[0,0,0]");
        cubeJson=Replace(cubeJson,"\"children\":[1,2]","\"children\":[1]");
        cubeJson=Replace(cubeJson,"\"scale\":[2,3,4]","\"scale\":[1,1,1]");
        cubeJson=Replace(cubeJson,"\"doubleSided\":true","\"doubleSided\":false");
        Glb(directory/"Cube.glb",cubeJson,cube);
        e999::ConvertGlb(directory/"Cube.glb",directory/"Cube.E999");
        const auto converted=e999::E999File::Load(directory/"Cube.E999");
        Check(converted.meshes[0].indices==std::vector<std::uint32_t>(e999::CubeMesh::Indices.begin(),e999::CubeMesh::Indices.end()),"Cube winding differs from engine mesh");
        // C-10: no glTF TANGENT, so MikkTSpace fills unit tangents (w = +-1) perpendicular to the
        // normal and along each face's dP/du, without splitting the per-face cube vertices.
        {const auto& mesh=converted.meshes[0];Check(mesh.vertices.size()==24,"MikkTSpace split cube vertices");
         for(std::size_t i=0;i<mesh.indices.size();i+=3){const auto& a=mesh.vertices[mesh.indices[i]];const auto& b=mesh.vertices[mesh.indices[i+1]];const auto& c=mesh.vertices[mesh.indices[i+2]];
          float e1[3],e2[3],t[3];const float du1=b.uv[0]-a.uv[0],dv1=b.uv[1]-a.uv[1],du2=c.uv[0]-a.uv[0],dv2=c.uv[1]-a.uv[1],det=du1*dv2-du2*dv1;Check(std::abs(det)>1e-6f,"Degenerate cube UVs");
          for(int k=0;k<3;++k){e1[k]=b.position[k]-a.position[k];e2[k]=c.position[k]-a.position[k];t[k]=(e1[k]*dv2-e2[k]*dv1)/det;}
          const float tl=std::sqrt(t[0]*t[0]+t[1]*t[1]+t[2]*t[2]);
          for(const auto* v:{&a,&b,&c}){const auto& g=v->tangent;Check(g[3]==1||g[3]==-1,"Converted tangent has no handedness");const float gl=std::sqrt(g[0]*g[0]+g[1]*g[1]+g[2]*g[2]);Check(std::abs(gl-1)<1e-3f,"Tangent is not unit length");
           Check(std::abs(g[0]*v->normal[0]+g[1]*v->normal[1]+g[2]*v->normal[2])<1e-3f,"Tangent not perpendicular to the normal");Check((g[0]*t[0]+g[1]*t[1]+g[2]*t[2])/tl>.999f,"Tangent does not follow dP/du");}}}
        // Version 6 files carry fallback axes, which load as "no tangent" (w = 0).
        {auto bytes=Read(directory/"Cube.E999");Check(bytes.size()>8,"Converted file too small");std::uint32_t version=6;std::memcpy(bytes.data()+4,&version,4);
         // Drop each material's v8 / v9 / v10 fields (height map, height scale, three layer maps, anisotropy, coat normal flag) so the bytes are a real v6 file.
         auto u32=[&](std::size_t at){std::uint32_t v;std::memcpy(&v,bytes.data()+at,4);return v;};auto text=[&](std::size_t& at){at+=4+u32(at);};
         const std::uint32_t meshCount=u32(16),materialCount=u32(20);std::size_t at=32;
         for(std::uint32_t m=0;m<meshCount;++m){text(at);const auto vertices=u32(at),indices=u32(at+4);at+=8+std::size_t(vertices)*96+std::size_t(indices)*4;Check(u32(at+4)==0,"Test cube has morphs");at+=8;}
         for(std::uint32_t m=0;m<materialCount;++m){text(at);at+=56;for(int k=0;k<4;++k)text(at);at+=16+16;text(at);text(at);at+=4+24;const auto begin=at;text(at);at+=4;for(int k=0;k<3;++k)text(at);at+=8+4;bytes.erase(bytes.begin()+begin,bytes.begin()+at);at=begin;}
         const auto size=static_cast<std::uint32_t>(bytes.size());std::memcpy(bytes.data()+8,&size,4);Write(directory/"CubeV6.E999",bytes);
         for(const auto& v:e999::E999File::Load(directory/"CubeV6.E999").meshes[0].vertices)Check(v.tangent[3]==0,"Version 6 tangent treated as valid");}
        // VRoid / VRM split one rig into several skins over the same bones: they import as one skeleton; skins that give a
        // shared joint different bind poses are still rejected. Inverse binds with float noise in the affine column import.
        {Bytes skinned;for(float v:{-1.f,-1.f,0.f,1.f,-1.f,0.f,0.f,1.f,0.f})F32(skinned,v);for(int i=0;i<3;++i)skinned.insert(skinned.end(),{0,0,0,0});for(int i=0;i<3;++i)for(float w:{1.f,0.f,0.f,0.f})F32(skinned,w);
         for(int i=0;i<16;++i)F32(skinned,i%5==0?1.f:(i==3?1e-8f:0.f));for(int i=0;i<16;++i)F32(skinned,i%5==0?1.f:(i==12?.5f:0.f));
         auto json=[](int secondBind){std::ostringstream s;s<<R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1,2]}],"nodes":[{"name":"Bone"},{"name":"Body","mesh":0,"skin":0},{"name":"Face","mesh":0,"skin":1}],)"
          <<R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2}}]}],"skins":[{"joints":[0],"inverseBindMatrices":3},{"joints":[0],"inverseBindMatrices":)"<<secondBind<<R"(}],)"
          <<R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[-1,-1,0],"max":[1,1,0]},{"bufferView":1,"componentType":5121,"count":3,"type":"VEC4"},{"bufferView":2,"componentType":5126,"count":3,"type":"VEC4"},{"bufferView":3,"componentType":5126,"count":1,"type":"MAT4"},{"bufferView":4,"componentType":5126,"count":1,"type":"MAT4"}],)"
          <<R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12},{"buffer":0,"byteOffset":48,"byteLength":48},{"buffer":0,"byteOffset":96,"byteLength":64},{"buffer":0,"byteOffset":160,"byteLength":64}],"buffers":[{"byteLength":224}]})";return s.str();};
         Glb(directory/"twoskins.glb",json(3),skinned);const auto merged=e999::ConvertGlb(directory/"twoskins.glb",directory/"twoskins.E999");Check(merged.objects==2,"Skins sharing a skeleton must import as one rig");
         Check(e999::E999File::Load(directory/"twoskins.E999").bones.size()>=1,"Merged rig lost its bones");
         Glb(directory/"twoposes.glb",json(4),skinned);Reject([&]{e999::ConvertGlb(directory/"twoposes.glb",directory/"twoposes.E999");});}
        std::cout << "Converter tests passed: " << directory.string() << '\n';
        return 0;
    }
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}

