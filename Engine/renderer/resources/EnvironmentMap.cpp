#include "EnvironmentMap.h"
#include "HdrImage.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D11/D3D11Device.h"
#include "Engine/core/Log.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <vector>
#include <future>
#include <array>
#include <fstream>
#include <sstream>
#include <cstdint>

namespace e999
{
    namespace
    {
        constexpr float Pi = 3.14159265359f;
        struct V { float x, y, z; };
        V operator+(V a, V b) { return { a.x+b.x, a.y+b.y, a.z+b.z }; }
        V operator*(V a, float s) { return { a.x*s, a.y*s, a.z*s }; }
        float Dot(V a, V b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
        V Cross(V a, V b) { return { a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x }; }
        V Normalize(V a) { return a * (1.0f / std::sqrt(std::max(Dot(a,a), 1e-12f))); }
        V Mix(V a, V b, float t) { return a*(1-t)+b*t; }
        float RadicalInverse(unsigned int bits)
        {
            bits = (bits << 16) | (bits >> 16);
            bits = ((bits & 0x55555555u) << 1) | ((bits & 0xaaaaaaaau) >> 1);
            bits = ((bits & 0x33333333u) << 2) | ((bits & 0xccccccccu) >> 2);
            bits = ((bits & 0x0f0f0f0fu) << 4) | ((bits & 0xf0f0f0f0u) >> 4);
            bits = ((bits & 0x00ff00ffu) << 8) | ((bits & 0xff00ff00u) >> 8);
            return static_cast<float>(bits) * 2.3283064365386963e-10f;
        }
        V Sky(V d)
        {
            if (d.y < 0) return Mix({0.12f,0.10f,0.08f}, {0.55f,0.48f,0.38f}, std::pow(1+d.y, 4.0f));
            V color = Mix({1.0f,1.15f,1.3f}, {0.12f,0.35f,0.85f}, std::sqrt(d.y));
            float cloud = std::pow(std::max(0.0f, Dot(d, Normalize({-0.7f,0.5f,0.5f}))), 28.0f)
                + 0.7f*std::pow(std::max(0.0f, Dot(d, Normalize({0.6f,0.25f,0.7f}))), 45.0f);
            return color + V{1.8f,1.7f,1.5f}*cloud;
        }
        V PanoramaLevel(const HdrImage* image, V direction)
        {
            if (!image) return Sky(direction);
            const float u = std::atan2(direction.z, direction.x) / (2 * Pi) + 0.5f;
            const float v = std::acos(std::clamp(direction.y, -1.0f, 1.0f)) / Pi;
            const float x = u * image->width - 0.5f, y = v * image->height - 0.5f;
            const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
            const auto texel = [&](int tx, int ty)
            {
                tx = (tx % image->width + image->width) % image->width;
                ty = std::clamp(ty, 0, image->height - 1);
                const size_t offset = (static_cast<size_t>(ty) * image->width + tx) * 3;
                return V{image->pixels[offset], image->pixels[offset+1], image->pixels[offset+2]};
            };
            return Mix(Mix(texel(ix,iy), texel(ix+1,iy), x-ix),
                Mix(texel(ix,iy+1),texel(ix+1,iy+1),x-ix),y-iy);
        }
        V Panorama(const std::vector<HdrImage>* images, V direction, float lod = 0)
        {
            if (!images) return Sky(direction);
            lod = std::clamp(lod, 0.0f, static_cast<float>(images->size()-1));
            const size_t level = static_cast<size_t>(lod);
            return Mix(PanoramaLevel(&(*images)[level], direction),
                PanoramaLevel(&(*images)[std::min(level+1,images->size()-1)], direction), lod-static_cast<float>(level));
        }
        V Direction(UINT face, float u, float v)
        {
            switch (face)
            {
            case 0: return Normalize({1,-v,-u});
            case 1: return Normalize({-1,-v,u});
            case 2: return Normalize({u,1,v});
            case 3: return Normalize({u,-1,-v});
            case 4: return Normalize({u,-v,1});
            default: return Normalize({-u,-v,-1});
            }
        }
        V ToWorld(V local, V n)
        {
            V tangent = Normalize(Cross(std::abs(n.z)<0.999f ? V{0,0,1}:V{1,0,0}, n));
            V bitangent = Cross(n,tangent);
            return Normalize(tangent*local.x+bitangent*local.y+n*local.z);
        }
        V SampleGgx(float x, float y, float roughness)
        {
            float alpha = roughness*roughness;
            float cosine = std::sqrt((1-y)/(1+(alpha*alpha-1)*y));
            float sine = std::sqrt(std::max(0.0f, 1-cosine*cosine));
            return { std::cos(2*Pi*x)*sine, std::sin(2*Pi*x)*sine, cosine };
        }
        using Pixels = std::vector<float>;
        // Diffuse irradiance is the exact cosine convolution of a <=128x64 panorama level:
        // every texel contributes by solid angle, so bright small lights cannot leave a
        // sample pattern that turns into stripes on curved surfaces.
        struct Texel { V direction, radiance; };
        std::vector<Texel> DiffuseSource(const std::vector<HdrImage>* image)
        {
            HdrImage sky;
            const HdrImage* level=nullptr;
            if (image) { for (const auto& candidate : *image) { level=&candidate; if (candidate.width<=128) break; } }
            else
            {
                sky.width=128; sky.height=64; sky.pixels.resize(size_t(128)*64*3);
                for (int y=0;y<64;++y) for (int x=0;x<128;++x)
                {
                    const float phi=((x+0.5f)/128-0.5f)*2*Pi, theta=(y+0.5f)/64*Pi;
                    const V c=Sky({std::sin(theta)*std::cos(phi),std::cos(theta),std::sin(theta)*std::sin(phi)});
                    const size_t o=(size_t(y)*128+x)*3; sky.pixels[o]=c.x; sky.pixels[o+1]=c.y; sky.pixels[o+2]=c.z;
                }
                level=&sky;
            }
            std::vector<Texel> texels; texels.reserve(size_t(level->width)*level->height);
            for (int y=0;y<level->height;++y)
            {
                const float theta=(y+0.5f)/level->height*Pi, solid=std::sin(theta)*(Pi/level->height)*(2*Pi/level->width);
                for (int x=0;x<level->width;++x)
                {
                    const float phi=((x+0.5f)/level->width-0.5f)*2*Pi;
                    const size_t o=(size_t(y)*level->width+x)*3;
                    texels.push_back({{std::sin(theta)*std::cos(phi),std::cos(theta),std::sin(theta)*std::sin(phi)},
                        V{level->pixels[o],level->pixels[o+1],level->pixels[o+2]}*(solid/Pi)});
                }
            }
            return texels;
        }
        Pixels CubeFace(UINT size, UINT face, float roughness, bool diffuse, const std::vector<HdrImage>* image = nullptr)
        {
            Pixels pixels(static_cast<std::size_t>(size)*size*4);
            const std::vector<Texel> source=diffuse?DiffuseSource(image):std::vector<Texel>{};
            for (UINT y=0; y<size; ++y) for (UINT x=0; x<size; ++x)
            {
                V n=Direction(face, 2*(x+0.5f)/size-1, 2*(y+0.5f)/size-1);
                V color{};
                float weight=0;
                if (diffuse) { for (const auto& t : source) { const float c=Dot(n,t.direction); if (c>0) color=color+t.radiance*c; } weight=1; }
                else if (roughness==0) { color=Panorama(image,n); weight=1; }
                else for (UINT s=0; s<512; ++s)
                {
                    float a=static_cast<float>(s)/512, b=RadicalInverse(s);
                    V h=ToWorld(SampleGgx(a,b,roughness),n);
                    V l=Normalize(h*(2*Dot(n,h))+n*(-1));
                    float ndl=std::max(0.0f,Dot(n,l));
                    float lod = 0;
                    if (image)
                    {
                        const float nh = std::max(0.00001f,Dot(n,h));
                        const float a2 = roughness*roughness*roughness*roughness;
                        const float denominator = nh*nh*(a2-1)+1;
                        const float pdf = std::max(a2/(4*Pi*denominator*denominator),0.000001f);
                        const float texelAngle = 4*Pi/(static_cast<float>((*image)[0].width)*(*image)[0].height);
                        lod = std::max(0.0f,0.5f*std::log2(1/(512*pdf*texelAngle))+1);
                    }
                    color=color+Panorama(image,l,lod)*ndl; weight+=ndl;
                }
                color=color*(1/std::max(weight,1e-6f));
                auto i=(static_cast<std::size_t>(y)*size+x)*4;
                pixels[i]=color.x; pixels[i+1]=color.y; pixels[i+2]=color.z; pixels[i+3]=1;
            }
            return pixels;
        }
        // Exact CPU integration results, keyed by input pixels, algorithm build and profile.
        // Each face retains the original arithmetic order; only independent faces run in parallel.
        std::vector<Pixels> FilteredFaces(UINT size,UINT mips,bool diffuse,const std::vector<HdrImage>* image=nullptr)
        {
            auto hash=[](std::uint64_t h,const void* data,size_t bytes) {
                const auto* p=static_cast<const unsigned char*>(data);
                for(size_t i=0;i<bytes;++i) h=(h^p[i])*1099511628211ull;
                return h;
            };
            std::uint64_t key=14695981039346656037ull;
            key=hash(key,__TIMESTAMP__,sizeof(__TIMESTAMP__));
#ifdef _DEBUG
            const UINT profile=1;
#else
            const UINT profile=0;
#endif
            key=hash(key,&profile,sizeof(profile)); key=hash(key,&size,sizeof(size)); key=hash(key,&mips,sizeof(mips)); key=hash(key,&diffuse,sizeof(diffuse));
            if(image) { const auto& source=(*image)[0]; key=hash(key,&source.width,sizeof(source.width)); key=hash(key,&source.height,sizeof(source.height)); key=hash(key,source.pixels.data(),source.pixels.size()*sizeof(float)); }
            std::vector<Pixels> result(6*mips);
            size_t total=0;
            for(UINT face=0;face<6;++face) for(UINT mip=0;mip<mips;++mip) { auto& p=result[face*mips+mip]; p.resize(size_t(size>>mip)*(size>>mip)*4);total+=p.size(); }
            wchar_t executable[32768]{}; GetModuleFileNameW(nullptr,executable,32768);
            std::ostringstream name; name<<std::hex<<key<<".ibl";
            const auto directory=std::filesystem::path(executable).parent_path()/L"Cache"/L"IBL";
            const auto path=directory/name.str();
            constexpr std::uint64_t magic=0x314c424939393945ull;
            {
                std::ifstream input(path,std::ios::binary); std::uint64_t storedMagic=0,storedKey=0,count=0,checksum=0;
                input.read(reinterpret_cast<char*>(&storedMagic),8); input.read(reinterpret_cast<char*>(&storedKey),8); input.read(reinterpret_cast<char*>(&count),8);
                if(input && storedMagic==magic && storedKey==key && count==total) {
                    std::uint64_t actual=14695981039346656037ull;
                    for(auto& p:result) { input.read(reinterpret_cast<char*>(p.data()),p.size()*sizeof(float));actual=hash(actual,p.data(),p.size()*sizeof(float)); }
                    input.read(reinterpret_cast<char*>(&checksum),8);
                    if(input && checksum==actual && input.peek()==std::char_traits<char>::eof()) return result;
                }
            }
            std::array<std::future<std::vector<Pixels>>,6> jobs;
            for(UINT face=0;face<6;++face) jobs[face]=std::async(std::launch::async,[=] {
                std::vector<Pixels> levels;
                for(UINT mip=0;mip<mips;++mip) levels.push_back(CubeFace(size>>mip,face,diffuse?1.f:float(mip)/float(mips-1),diffuse,image));
                return levels;
            });
            for(UINT face=0;face<6;++face) { auto levels=jobs[face].get(); for(UINT mip=0;mip<mips;++mip) result[face*mips+mip]=std::move(levels[mip]); }
            std::error_code error;std::filesystem::create_directories(directory,error);
            if(!error) {
                const auto temporary=path.wstring()+L"."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetCurrentThreadId())+L".tmp";
                std::ofstream output(temporary,std::ios::binary|std::ios::trunc);
                const std::uint64_t count=total;
                output.write(reinterpret_cast<const char*>(&magic),8); output.write(reinterpret_cast<const char*>(&key),8);output.write(reinterpret_cast<const char*>(&count),8);
                std::uint64_t checksum=14695981039346656037ull;
                for(const auto& p:result) { output.write(reinterpret_cast<const char*>(p.data()),p.size()*sizeof(float)); checksum=hash(checksum,p.data(),p.size()*sizeof(float)); }
                output.write(reinterpret_cast<const char*>(&checksum),8); output.close();
                if(output) MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING);
                std::filesystem::remove(temporary,error);
            }
            return result;
        }
        Pixels Brdf(UINT size)
        {
            Pixels pixels(static_cast<std::size_t>(size)*size*4);
            for (UINT y=0;y<size;++y) for (UINT x=0;x<size;++x)
            {
                float roughness=(y+0.5f)/size, ndv=(x+0.5f)/size;
                V v{std::sqrt(1-ndv*ndv),0,ndv};
                float a=0,b=0, alpha=roughness*roughness, alpha2=alpha*alpha;
                for (UINT s=0;s<256;++s)
                {
                    V h=SampleGgx(static_cast<float>(s)/256,RadicalInverse(s),roughness);
                    float vdh=std::max(0.0f,Dot(v,h));
                    V l=Normalize(h*(2*vdh)+v*(-1));
                    float ndl=std::max(0.0f,l.z);
                    if (ndl<=0) continue;
                    float vis=0.5f/std::max(ndl*std::sqrt(ndv*ndv*(1-alpha2)+alpha2)
                        +ndv*std::sqrt(ndl*ndl*(1-alpha2)+alpha2),1e-6f);
                    float weight=4*vis*ndl*vdh/std::max(h.z,1e-6f);
                    float fc=std::pow(1-vdh,5.0f);
                    a+=(1-fc)*weight; b+=fc*weight;
                }
                auto i=(static_cast<std::size_t>(y)*size+x)*4;
                pixels[i]=a/256; pixels[i+1]=b/256; pixels[i+2]=0; pixels[i+3]=1;
            }
            return pixels;
        }
        Microsoft::WRL::ComPtr<ID3D12Resource> UploadD3D12(const D3D12Device& device,
            D3D12CommandContext& context, UINT size, UINT faces, UINT mipCount, const std::vector<Pixels>& data)
        {
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width=desc.Height=size;
            desc.DepthOrArraySize=static_cast<UINT16>(faces);
            desc.MipLevels=static_cast<UINT16>(mipCount);
            desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
            desc.SampleDesc.Count=1;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type=D3D12_HEAP_TYPE_DEFAULT;
            heap.CreationNodeMask=heap.VisibleNodeMask=1;
            Microsoft::WRL::ComPtr<ID3D12Resource> texture;
            if (FAILED(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(texture.GetAddressOf()))))
                throw std::runtime_error("Environment texture creation failed.");
            std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(data.size());
            UINT64 bytes=0;
            device.GetDevice()->GetCopyableFootprints(&desc,0,static_cast<UINT>(data.size()),0,footprints.data(),nullptr,nullptr,&bytes);
            D3D12_RESOURCE_DESC buffer{};
            buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            buffer.Width=bytes; buffer.Height=1;
            buffer.DepthOrArraySize=buffer.MipLevels=1;
            buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            heap.Type=D3D12_HEAP_TYPE_UPLOAD;
            Microsoft::WRL::ComPtr<ID3D12Resource> upload;
            if (FAILED(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(upload.GetAddressOf()))))
                throw std::runtime_error("Environment upload allocation failed.");
            void* mapped=nullptr;
            D3D12_RANGE readRange{0,0};
            if (FAILED(upload->Map(0,&readRange,&mapped))) throw std::runtime_error("Environment upload map failed.");
            for (UINT i=0;i<static_cast<UINT>(data.size());++i)
                for (UINT y=0;y<footprints[i].Footprint.Height;++y)
                    std::memcpy(static_cast<unsigned char*>(mapped)+footprints[i].Offset+static_cast<SIZE_T>(y)*footprints[i].Footprint.RowPitch,
                        data[i].data()+static_cast<SIZE_T>(y)*footprints[i].Footprint.Width*4,footprints[i].Footprint.Width*4*sizeof(float));
            upload->Unmap(0,nullptr);
            context.UploadTexture(texture.Get(),upload.Get(),footprints);
            return texture;
        }
        // D3D11: an immutable R32G32B32A32 texture (a cube when it has 6 faces) with every face / mip as initial data.
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> UploadD3D11(const D3D11Device& device, UINT size, UINT faces, UINT mipCount, const std::vector<Pixels>& data)
        {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = desc.Height = size;
            desc.MipLevels = mipCount;
            desc.ArraySize = faces;
            desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            desc.MiscFlags = faces == 6 ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0;
            if (data.size() != static_cast<size_t>(faces) * mipCount) throw std::invalid_argument("Environment upload needs every face and mip.");
            std::vector<D3D11_SUBRESOURCE_DATA> initial(data.size());
            for (UINT i = 0; i < static_cast<UINT>(data.size()); ++i)
            {
                const UINT width = std::max(1u, size >> (i % mipCount));
                initial[i] = {data[i].data(), width * 4 * static_cast<UINT>(sizeof(float)), 0};
            }
            Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
            if (FAILED(device.GetDevice()->CreateTexture2D(&desc, initial.data(), texture.GetAddressOf())))
                throw std::runtime_error("D3D11 environment texture creation failed.");
            D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = desc.Format;
            if (faces == 6) { srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE; srv.TextureCube.MipLevels = mipCount; }
            else { srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; srv.Texture2D.MipLevels = mipCount; }
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
            if (FAILED(device.GetDevice()->CreateShaderResourceView(texture.Get(), &srv, view.GetAddressOf())))
                throw std::runtime_error("D3D11 environment view creation failed.");
            return view;
        }
    }

    EnvironmentMap::Uploaded EnvironmentMap::Upload(const GraphicsDevice& device, UINT size, UINT faces, UINT mipCount, const std::vector<std::vector<float>>& data)
    {
        Uploaded result;
        if (device.Backend() == GraphicsBackend::D3D11) result.d3d11 = UploadD3D11(D3D11Device::From(device), size, faces, mipCount, data);
        else
        {
            const auto& d3d12 = D3D12Device::From(device);
            D3D12CommandContext context(d3d12);
            result.d3d12 = UploadD3D12(d3d12, context, size, faces, mipCount, data);
        }
        return result;
    }

    EnvironmentMap::EnvironmentMap(const GraphicsDevice& device)
    {
        Log::Info("Building sky environment, GGX reflection mips and BRDF LUT...");
        auto radiance=FilteredFaces(64,7,false);
        auto irradiance=FilteredFaces(16,1,true);
        auto uploaded=Upload(device,64,6,7,radiance); m_Radiance=uploaded.d3d12; m_D3D11Radiance=uploaded.d3d11;
        uploaded=Upload(device,16,6,1,irradiance); m_Irradiance=uploaded.d3d12; m_D3D11Irradiance=uploaded.d3d11;
        uploaded=Upload(device,64,1,1,{Brdf(64)}); m_Brdf=uploaded.d3d12; m_D3D11Brdf=uploaded.d3d11;
        wchar_t executable[32768]{};
        const DWORD pathLength = GetModuleFileNameW(nullptr, executable, 32768);
        if (pathLength == 0 || pathLength >= 32768) throw std::runtime_error("HDRI executable path query failed.");
        const auto path = std::filesystem::path(executable).parent_path() / L"Assets" / L"Environments" / L"Studio.hdr";
        if (std::filesystem::exists(path))
        {
            try
            {
                m_Default = std::make_shared<HdrImage>(HdrImage::Load(path));
                BuildHdri(device, *m_Default);
                Log::Info("Studio.hdr loaded: HDR sky, GGX reflection and diffuse IBL ready.");
            }
            catch (const std::exception& error)
            {
                const std::string message = std::string("HDRI unavailable; using procedural sky: ") + error.what();
                Log::Info(message.c_str());
            }
        }
        else Log::Info("Studio.hdr not found; using procedural sky.");
        Log::Info("Environment IBL ready.");
    }

    // GGX-filtered radiance (256, 9 mips) and diffuse irradiance cubes from an equirect panorama.
    void EnvironmentMap::BuildHdri(const GraphicsDevice& device, const HdrImage& source)
    {
        std::vector<HdrImage> image{source};
        while (image.back().width > 1 || image.back().height > 1)
        {
            const auto& previous = image.back();
            HdrImage mip;
            mip.width = std::max(1,previous.width/2);
            mip.height = std::max(1,previous.height/2);
            mip.pixels.resize(static_cast<size_t>(mip.width)*mip.height*3);
            for (int y=0;y<mip.height;++y) for (int x=0;x<mip.width;++x)
                for (int c=0;c<3;++c)
                {
                    float sum = 0;
                    for (int dy=0;dy<2;++dy) for (int dx=0;dx<2;++dx)
                    {
                        const int sx=std::min(previous.width-1,x*2+dx), sy=std::min(previous.height-1,y*2+dy);
                        sum += previous.pixels[(static_cast<size_t>(sy)*previous.width+sx)*3+c];
                    }
                    mip.pixels[(static_cast<size_t>(y)*mip.width+x)*3+c]=sum*0.25f;
                }
            image.push_back(std::move(mip));
        }
        Log::Info("Building HDRI reflection and diffuse lighting...");
        const auto radiance=FilteredFaces(256,9,false,&image);
        const auto irradiance=FilteredFaces(32,1,true,&image);
        auto uploaded = Upload(device,256,6,9,radiance); m_HdriRadiance = uploaded.d3d12; m_D3D11HdriRadiance = uploaded.d3d11;
        uploaded = Upload(device,32,6,1,irradiance); m_HdriIrradiance = uploaded.d3d12; m_D3D11HdriIrradiance = uploaded.d3d11;
        m_UseHdri = m_HdriWanted;
    }

    void EnvironmentMap::SetImage(const GraphicsDevice& device, const HdrImage* image)
    {
        if (image) BuildHdri(device, *image);
        else if (m_Default) BuildHdri(device, *m_Default);
        else { m_HdriRadiance.Reset(); m_HdriIrradiance.Reset(); m_D3D11HdriRadiance.Reset(); m_D3D11HdriIrradiance.Reset(); m_UseHdri = false; }
        Log::Info("Environment IBL ready.");
    }

    void EnvironmentMap::BuildLocalReflection(const GraphicsDevice& device, const HdrImage& source)
    {
        std::vector<HdrImage> image{source};
        while (image.back().width > 1 || image.back().height > 1)
        {
            const auto& previous = image.back();
            HdrImage mip;
            mip.width=std::max(1,previous.width/2);mip.height=std::max(1,previous.height/2);
            mip.pixels.resize(static_cast<size_t>(mip.width)*mip.height*3);
            for(int y=0;y<mip.height;++y) for(int x=0;x<mip.width;++x) for(int c=0;c<3;++c)
            {
                float value=0;
                for(int dy=0;dy<2;++dy) for(int dx=0;dx<2;++dx)
                    value+=previous.pixels[(static_cast<size_t>(std::min(y*2+dy,previous.height-1))*previous.width
                        +std::min(x*2+dx,previous.width-1))*3+c]*0.25f;
                mip.pixels[(static_cast<size_t>(y)*mip.width+x)*3+c]=value;
            }
            image.push_back(std::move(mip));
        }
        auto radiance=FilteredFaces(256,9,false,&image);
        auto uploaded=Upload(device,256,6,9,radiance); m_LocalRadiance=uploaded.d3d12; m_D3D11LocalRadiance=uploaded.d3d11;
        m_UseLocal=true;
        Log::Info("Local raster reflection probe ready.");
    }

    void EnvironmentMap::CreateViews(ID3D12Device* device, D3D12_CPU_DESCRIPTOR_HANDLE handle, UINT stride) const
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        const auto radiance=m_UseLocal ? m_LocalRadiance : m_UseHdri ? m_HdriRadiance : m_Radiance;
        srv.Format=radiance->GetDesc().Format;
        srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE;
        srv.TextureCube.MipLevels=radiance->GetDesc().MipLevels;
        device->CreateShaderResourceView(radiance.Get(),&srv,handle);
        handle.ptr+=stride;
        srv.Format=(m_UseHdri ? m_HdriIrradiance : m_Irradiance)->GetDesc().Format;
        srv.TextureCube.MipLevels=1;
        device->CreateShaderResourceView((m_UseHdri ? m_HdriIrradiance : m_Irradiance).Get(),&srv,handle);
        handle.ptr+=stride;
        srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Format=m_Brdf->GetDesc().Format;
        srv.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(m_Brdf.Get(),&srv,handle);
    }

    void EnvironmentMap::GetD3D11Views(ID3D11ShaderResourceView* views[3]) const
    {
        views[0] = (m_UseLocal ? m_D3D11LocalRadiance : m_UseHdri ? m_D3D11HdriRadiance : m_D3D11Radiance).Get();
        views[1] = (m_UseHdri ? m_D3D11HdriIrradiance : m_D3D11Irradiance).Get();
        views[2] = m_D3D11Brdf.Get();
    }
}