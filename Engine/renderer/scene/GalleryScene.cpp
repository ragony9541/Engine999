#include "GalleryScene.h"
#include "Camera.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/SphereMesh.h"
#include <cmath>

namespace e999
{
    namespace
    {
        std::shared_ptr<Mesh> Ring(const GraphicsDevice& device, GraphicsContext& context, float radius, float tube)
        {
            std::vector<MeshVertex> vertices;
            std::vector<std::uint32_t> indices;
            constexpr unsigned major = 256, minor = 32;
            for (unsigned i=0;i<=major;++i)
                for (unsigned j=0;j<=minor;++j)
                {
                    float u=float(i)/major, v=float(j)/minor;
                    float a=u*DirectX::XM_2PI, b=v*DirectX::XM_2PI;
                    float x=std::cos(a), z=std::sin(a), c=std::cos(b), y=std::sin(b);
                    vertices.push_back({{x*(radius+tube*c),tube*y,z*(radius+tube*c)},
                        {1,1,1,1},{x*c,y,z*c},{u,v}});
                }
            for (unsigned i=0;i<major;++i)
                for (unsigned j=0;j<minor;++j)
                {
                    unsigned a=i*(minor+1)+j,b=a+minor+1;
                    indices.insert(indices.end(),{a,a+1,b,a+1,b+1,b});
                }
            return std::make_shared<Mesh>(device,context,vertices,indices);
        }

        std::shared_ptr<Mesh> Plinth(const GraphicsDevice& device, GraphicsContext& context)
        {
            const DirectX::XMFLOAT2 profile[]={{0,0},{1.3f,0},{1.4f,0.08f},{1.4f,0.18f},
                {1.32f,0.26f},{1.25f,0.3f},{1.25f,0.62f},{1.3f,0.68f},{1.3f,0.76f},{1.23f,0.82f},{0,0.82f}};
            std::vector<MeshVertex> vertices;
            std::vector<std::uint32_t> indices;
            for (unsigned p=0;p<10;++p)
            {
                float dr=profile[p+1].x-profile[p].x,dy=profile[p+1].y-profile[p].y;
                float length=std::sqrt(dr*dr+dy*dy);
                unsigned start=static_cast<unsigned>(vertices.size());
                for (unsigned i=0;i<=384;++i)
                {
                    float angle=float(i)/384*DirectX::XM_2PI;
                    float x=std::cos(angle),z=std::sin(angle);
                    for (unsigned k=0;k<2;++k)
                        vertices.push_back({{x*profile[p+k].x,profile[p+k].y,z*profile[p+k].x},
                            {1,1,1,1},{x*dy/length,-dr/length,z*dy/length},{float(i)/384,float(p+k)/10}});
                    if(i<384) {unsigned a=start+i*2;indices.insert(indices.end(),{a,a+1,a+2,a+2,a+1,a+3});}
                }
            }
            return std::make_shared<Mesh>(device,context,vertices,indices);
        }
    }

    Scene CreateRasterFeatureScene(const GraphicsDevice& device,GraphicsContext& context,const Scene& gallery)
    {
        Scene scene=gallery;
        auto sphere=SphereMesh::Create(device,context,64,128);
        for (unsigned i=0;i<2;++i)
        {
            SceneObject glass; glass.mesh=sphere; glass.castsShadow=false;
            glass.material.glass=true; glass.material.doubleSided=true;
            glass.material.baseColor=i ? DirectX::XMFLOAT4{.85f,.96f,.99f,1} : DirectX::XMFLOAT4{.99f,.85f,.65f,1};
            glass.material.thickness=.8f; glass.material.roughness=.08f;
            glass.transform.position={-2.f+i*.8f,1.05f,-1.f+i*.6f}; glass.transform.scale={1.8f,1.8f,1.8f};
            scene.Add(glass);
        }
        Decal stripe; stripe.transform.position={1,.01f,-2}; stripe.transform.scale={3,.15f,3};
        stripe.color={.8f,.4f,.04f,.85f}; stripe.pattern=1; stripe.roughness=.8f;
        scene.AddDecal(stripe);
        Decal crack; crack.transform.position={3,.01f,-1}; crack.transform.scale={2,.15f,2};
        crack.color={.005f,.006f,.008f,.9f}; crack.pattern=2; crack.roughness=.95f;
        scene.AddDecal(crack);
        return scene;
    }

    void SetGalleryCamera(Camera& camera)
    {
        camera.LookAt({6.6f,3.5f,-10.5f},{0,2.0f,1.2f});
    }

    Scene CreateGalleryScene(const GraphicsDevice& device, GraphicsContext& context)
    {
        using namespace DirectX;
        Scene scene;
        auto cube=std::make_shared<Mesh>(device,context,
            std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),
            std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
        auto sphere=SphereMesh::Create(device,context);
        auto mediumSphere=SphereMesh::Create(device,context,32,64);
        auto lowSphere=SphereMesh::Create(device,context,16,32);
        auto ring=Ring(device,context,1.65f,0.045f);
        auto trim=Ring(device,context,1.3f,0.018f);
        auto plinth=Plinth(device,context);
        auto material=[](XMFLOAT4 color,float metal,float rough)
        { Material m;m.baseColor=color;m.metallic=metal;m.roughness=rough;return m; };
        auto stone=material({0.075f,0.09f,0.11f,1},0,0.32f);
        auto wall=material({0.055f,0.065f,0.085f,1},0,0.78f);
        auto bronze=material({0.65f,0.34f,0.105f,1},0.92f,0.24f);
        auto silver=material({0.64f,0.73f,0.82f,1},1,0.2f);
        auto blue=material({0.025f,0.13f,0.23f,1},0.7f,0.26f);
        bool probeVisible = true;
        int reflectionProbe = -1;
        auto add=[&](std::shared_ptr<Mesh> mesh,Material m,XMFLOAT3 pos,XMFLOAT3 scale=XMFLOAT3{1,1,1},XMFLOAT3 rot=XMFLOAT3{})
        {
            SceneObject o;o.reflectionProbe=reflectionProbe;o.allowSelfReflection=(mesh!=sphere && mesh!=cube);
            o.visibleInReflectionProbe=probeVisible;o.mesh=mesh;o.material=m;o.transform.position=pos;o.transform.scale=scale;o.transform.rotation=rot;
            o.boxOccluder=mesh==cube && !m.glass && !m.alphaMasked;
            if(mesh==sphere) o.lods={{mediumSphere,160},{lowSphere,48}};
            scene.Add(o);
        };
        add(cube,wall,{0,-0.16f,1},{16,0.3f,20});
        for(int x=-4;x<4;++x) for(int z=-4;z<6;++z)
        {
            auto tile=stone;float tint=((x+z)&1)?1.08f:1;
            tile.baseColor.x*=tint;tile.baseColor.y*=tint;tile.baseColor.z*=tint;
            add(cube,tile,{x*2.0f+1,0,z*2.0f+1},{1.985f,0.025f,1.985f});
        }
        add(cube,wall,{0,3.5f,9},{16,7,0.4f});
        add(cube,wall,{-8,3.5f,1},{0.4f,7,16});
        add(cube,wall,{8,3.5f,1},{0.4f,7,16});
        add(cube,wall,{0,7,1},{16,0.25f,16});
        for(int x=-3;x<=3;++x)
        {
            add(cube,stone,{x*2.2f,3.2f,8.7f},{0.16f,6.4f,0.18f});
            add(cube,bronze,{x*2.2f,3.2f,8.58f},{0.025f,6.0f,0.02f});
        }
        probeVisible = false;
        reflectionProbe = 0;
        add(plinth,stone,{0,0.02f,1});
        add(trim,bronze,{0,0.76f,1});
        add(trim,bronze,{0,0.2f,1},{1.06f,1,1.06f});
        add(cube,bronze,{0,1.18f,1},{0.08f,0.8f,0.08f});
        XMFLOAT3 rotations[]={{XM_PIDIV2,0,0},{0.55f,0,0.85f},{-0.55f,0,-0.85f}};
        for(int i=0;i<3;++i)
        {
            add(ring,i==1?silver:bronze,{0,2.65f,1},{1,1,1},rotations[i]);
            float a=0.6f+i*1.8f;
            XMFLOAT3 offset;
            XMStoreFloat3(&offset,XMVector3TransformCoord(XMVectorSet(1.65f*std::cos(a),0,1.65f*std::sin(a),1),
                XMMatrixRotationRollPitchYaw(rotations[i].x,rotations[i].y,rotations[i].z)));
            add(sphere,silver,{offset.x,2.65f+offset.y,1+offset.z},{0.23f,0.23f,0.23f});
        }
        for(int i=0;i<9;++i)
        {
            float a=i*2.399963f;
            float y=(i-4)*0.075f,r=std::sqrt(std::max(0.0f,0.13f-y*y));
            add(sphere,(i&1)?bronze:blue,{r*std::cos(a),2.65f+y,1+r*std::sin(a)},{0.45f,0.45f,0.45f});
        }
        for(int side : {-1,1})
        {
            reflectionProbe = side<0 ? 1 : 2;
            add(plinth,stone,{side*4.0f,0.02f,4},{0.65f,0.8f,0.65f});
            add(sphere,side<0?bronze:silver,{side*4.0f,1.45f,4},{1.15f,1.5f,1.15f});
            add(trim,bronze,{side*4.0f,0.62f,4},{0.65f,1,0.65f});
        }
        probeVisible = true;
        reflectionProbe = -1;
        for(int side : {-1,1}) for(int z=0;z<3;++z)
        {
            Material glow=wall;glow.emissiveColor={3.5f,2.6f,1.6f};
            add(cube,glow,{side*5.6f,6.83f,-3.0f+z*4},{0.07f,0.04f,2.8f});
        }
        auto spot=[&](XMFLOAT3 pos,XMFLOAT3 target,XMFLOAT3 color,float intensity,float angle)
        {
            Light l;l.type=LightType::Spot;l.position=pos;l.direction={target.x-pos.x,target.y-pos.y,target.z-pos.z};
            l.color=color;l.intensity=intensity;l.range=18;l.innerAngle=angle*0.65f;l.outerAngle=angle;scene.AddLight(l);
        };
        spot({-3,6,-2},{0,2,1},{1,0.78f,0.48f},150,32);
        spot({4,5,3},{0,2.6f,1},{0.48f,0.7f,1},115,30);
        spot({0,5.8f,6},{0,2,1},{1,0.93f,0.78f},100,25);
        spot({-4,5,2},{-4,0.8f,4},{1,0.78f,0.5f},65,24);
        spot({4,5,2},{4,0.8f,4},{0.65f,0.8f,1},65,24);
        return scene;
    }
}

