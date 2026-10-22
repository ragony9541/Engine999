#pragma once
#include "Engine/world/Scene.h"
#include "Engine/renderer/resources/Mesh.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace e999
{
    // Conservative current-frame software depth tiles. Only explicitly authored
    // solid box occluders participate; near-plane intersections remain visible.
    class VisibilityTiles
    {
    public:
        static constexpr int Width=64, Height=36;
        struct Bounds { float x0=1e9f,y0=1e9f,x1=-1e9f,y1=-1e9f,z=1; bool valid=false; };
        VisibilityTiles() { m_Depth.fill(1); }
        static bool Project(const SceneObject& object, DirectX::FXMMATRIX vp,
            std::array<DirectX::XMFLOAT3,8>& corners, Bounds& bounds)
        {
            using namespace DirectX;
            const auto lo=object.mesh->GetMinimum(), hi=object.mesh->GetMaximum();
            const auto world=object.transform.GetMatrix();
            const auto transform=XMLoadFloat4x4(&world) * vp;
            for (unsigned i=0;i<8;++i)
            {
                XMFLOAT4 p;
                XMStoreFloat4(&p,XMVector4Transform(XMVectorSet(i&1?hi.x:lo.x,i&2?hi.y:lo.y,i&4?hi.z:lo.z,1),transform));
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !std::isfinite(p.w) || p.w<=.001f || p.z<0) return false;
                corners[i]={(p.x/p.w*.5f+.5f)*Width,(-p.y/p.w*.5f+.5f)*Height,p.z/p.w};
                if (std::abs(corners[i].x)>1e6f || std::abs(corners[i].y)>1e6f || !std::isfinite(corners[i].z)) return false;
                bounds.x0=std::min(bounds.x0,corners[i].x); bounds.x1=std::max(bounds.x1,corners[i].x);
                bounds.y0=std::min(bounds.y0,corners[i].y); bounds.y1=std::max(bounds.y1,corners[i].y);
                bounds.z=std::min(bounds.z,corners[i].z);
            }
            bounds.valid=true; return true;
        }
        void Add(const SceneObject& object, DirectX::FXMMATRIX vp)
        {
            if (!object.boxOccluder || object.material.Transparent() || object.material.AlphaTested() || object.material.windStrength>0) return;
            std::array<DirectX::XMFLOAT3,8> p; Bounds b;
            if (!Project(object,vp,p,b)) return;
            const unsigned triangles[][3]={{0,1,3},{0,3,2},{4,6,7},{4,7,5},{0,4,5},{0,5,1},
                {2,3,7},{2,7,6},{0,2,6},{0,6,4},{1,5,7},{1,7,3}};
            for (const auto& t:triangles)
            {
                const auto a=p[t[0]], c=p[t[1]], d=p[t[2]];
                const auto edge=[](const DirectX::XMFLOAT3& u,const DirectX::XMFLOAT3& v,float x,float y)
                    { return (v.x-u.x)*(y-u.y)-(v.y-u.y)*(x-u.x); };
                const float area=edge(a,c,d.x,d.y);
                if (std::abs(area)<1e-6f) continue;
                const float sign=area>0?1.f:-1.f;
                const float depth=std::max({a.z,c.z,d.z})+.00001f;
                const int x0=std::clamp(int(std::floor(std::min({a.x,c.x,d.x}))),0,Width-1);
                const int x1=std::clamp(int(std::ceil(std::max({a.x,c.x,d.x}))),0,Width);
                const int y0=std::clamp(int(std::floor(std::min({a.y,c.y,d.y}))),0,Height-1);
                const int y1=std::clamp(int(std::ceil(std::max({a.y,c.y,d.y}))),0,Height);
                for (int y=y0;y<y1;++y) for (int x=x0;x<x1;++x)
                {
                    bool covered=true;
                    for (unsigned k=0;k<4;++k)
                    {
                        const float px=float(x+(k&1)),py=float(y+((k>>1)&1));
                        covered &= sign*edge(a,c,px,py)>1e-5f && sign*edge(c,d,px,py)>1e-5f && sign*edge(d,a,px,py)>1e-5f;
                    }
                    if (covered) m_Depth[y*Width+x]=std::min(m_Depth[y*Width+x],depth);
                }
            }
        }
        bool Hidden(const SceneObject& object, DirectX::FXMMATRIX vp, float margin) const
        {
            if (object.boxOccluder || object.material.windStrength>0) return false;
            std::array<DirectX::XMFLOAT3,8> p; Bounds b;
            if (!Project(object,vp,p,b)) return false;
            if (b.x0<0 || b.y0<0 || b.x1>Width || b.y1>Height) return false;
            const int x0=std::clamp(int(std::floor(b.x0-margin)),0,Width-1),x1=std::clamp(int(std::floor(b.x1+margin)),0,Width-1);
            const int y0=std::clamp(int(std::floor(b.y0-margin)),0,Height-1),y1=std::clamp(int(std::floor(b.y1+margin)),0,Height-1);
            for (int y=y0;y<=y1;++y) for(int x=x0;x<=x1;++x)
                if (b.z <= m_Depth[y*Width+x]+.0001f) return false;
            return true;
        }
        static float PixelDiameter(const SceneObject& object, DirectX::FXMMATRIX vp, unsigned width, unsigned height)
        {
            std::array<DirectX::XMFLOAT3,8> p; Bounds b;
            if (!Project(object,vp,p,b)) return std::numeric_limits<float>::infinity();
            return std::max((b.x1-b.x0)*width/Width,(b.y1-b.y0)*height/Height);
        }
    private:
        std::array<float,Width*Height> m_Depth;
    };
}
