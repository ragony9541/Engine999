#include "SkyImage.h"
#include "Engine/core/Parallel.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace e999 {
namespace {
constexpr double Pi=3.14159265358979323846;
struct Rgb{double r=0,g=0,b=0;};
// Bilinear lookup in a width x height RGB(A) table addressed by (u wrapped, v clamped) in texels.
template<class Fetch> Rgb Bilinear(double fx,double fy,unsigned width,unsigned height,Fetch fetch){
 fy=std::clamp(fy,0.,double(height-1));const double x0=std::floor(fx),y0=std::floor(fy),tx=fx-x0,ty=fy-y0;
 auto wrap=[&](double x){long long v=(long long)x%(long long)width;return unsigned(v<0?v+width:v);};
 const unsigned xa=wrap(x0),xb=wrap(x0+1),ya=unsigned(y0),yb=std::min(ya+1,height-1);
 const Rgb a=fetch(xa,ya),b=fetch(xb,ya),c=fetch(xa,yb),d=fetch(xb,yb);
 auto mix=[&](double p,double q,double s,double t){return (p*(1-tx)+q*tx)*(1-ty)+(s*(1-tx)+t*tx)*ty;};
 return {mix(a.r,b.r,c.r,d.r),mix(a.g,b.g,c.g,d.g),mix(a.b,b.b,c.b,d.b)};
}
Rgb SampleEquirect(const HdrImage& image,double x,double y,double z){
 const double u=std::atan2(z,x)/(2*Pi)+.5,v=std::acos(std::clamp(y,-1.,1.))/Pi;
 return Bilinear(u*image.width-.5,v*image.height-.5,unsigned(image.width),unsigned(image.height),[&](unsigned px,unsigned py){const size_t i=(size_t(py)*image.width+px)*3;return Rgb{image.pixels[i],image.pixels[i+1],image.pixels[i+2]};});
}
// Value noise and 5-octave fBm for the cloud deck (deterministic, no textures).
double Hash(int x,int y){unsigned h=unsigned(x)*374761393u+unsigned(y)*668265263u;h=(h^(h>>13))*1274126177u;return double(h^(h>>16))/4294967295.0;}
double Noise(double x,double y){const double fx=std::floor(x),fy=std::floor(y),tx=x-fx,ty=y-fy,sx=tx*tx*(3-2*tx),sy=ty*ty*(3-2*ty);const int ix=int(fx),iy=int(fy);
 const double a=Hash(ix,iy),b=Hash(ix+1,iy),c=Hash(ix,iy+1),d=Hash(ix+1,iy+1);return (a*(1-sx)+b*sx)*(1-sy)+(c*(1-sx)+d*sx)*sy;}
double Fbm(double x,double y){double sum=0,amplitude=.5,scale=1;for(int octave=0;octave<5;++octave){sum+=amplitude*Noise(x*scale,y*scale);scale*=2.03;amplitude*=.5;}return sum/.96875;}
DirectX::XMFLOAT3 Zenith(const AtmosphereState& a){const unsigned W=AtmosphereState::LutWidth;const auto& t=a.lut[size_t(AtmosphereState::LutHeight-1)*W+W/2];return {t.x,t.y,t.z};}void Check(const HdrImage& image){if(image.width<2||image.height<1||image.pixels.size()!=size_t(image.width)*image.height*3)throw std::invalid_argument("Invalid HDRI panorama.");}
}
DirectX::XMFLOAT3 CloudySky(const AtmosphereState& a,const DirectX::XMFLOAT3& sky,double dx,double dy,double dz,float clouds){
 if(clouds<=0||dy<=.002)return sky;
 // Flat deck: horizontal distance grows towards the horizon, which also thins the clouds there.
 const double px=dx/(dy+.06)*.9,pz=dz/(dy+.06)*.9,n=Fbm(px+17.3,pz-4.1),edge=1-clouds;
 double density=std::clamp((n-edge+.12)/.24,0.,1.);density=density*density*(3-2*density)*std::clamp(dy/.12,0.,1.);if(density<=0)return sky;
 const auto zenith=Zenith(a);const double mu=dx*a.sunDirection.x+dy*a.sunDirection.y+dz*a.sunDirection.z,forward=std::pow(std::max(mu,0.),8);
 const double lit=(.2+.35*forward)*(1-.55*density),ambient=1.6;
 const double cr=a.sunIrradiance.x*lit+zenith.x*ambient,cg=a.sunIrradiance.y*lit+zenith.y*ambient,cb=a.sunIrradiance.z*lit+zenith.z*ambient;
 return {float(sky.x*(1-density)+cr*density),float(sky.y*(1-density)+cg*density),float(sky.z*(1-density)+cb*density)};
}
std::vector<DirectX::XMFLOAT4> CloudySkyLut(const AtmosphereState& a,float clouds,unsigned width,unsigned height){
 auto lut=ResizeSkyLut(a.lut,AtmosphereState::LutWidth,AtmosphereState::LutHeight,width,height);
 ParallelChunks(size_t(height),8,[&](size_t begin,size_t end,size_t){
  for(size_t y=begin;y<end;++y)for(unsigned x=0;x<width;++x){
   const double u=(x+.5)/width,v=(y+.5)/height,s=v-.5,latitude=(s<0?-1:1)*(4*s*s)*Pi*.5,azimuth=(u-.5)*2*Pi;auto& t=lut[size_t(y)*width+x];
   const double dx=std::cos(latitude)*std::cos(azimuth),dy=std::sin(latitude),dz=std::cos(latitude)*std::sin(azimuth);const auto c=CloudySky(a,{t.x,t.y,t.z},dx,dy,dz,clouds);const auto n=NightSky(a,dx,dy,dz);const float clear=1-.9f*clouds;t={c.x+n.x*clear,c.y+n.y*clear,c.z+n.z*clear,1};}});
 return lut;
}
HdrImage AtmosphereEquirect(const AtmosphereState& atmosphere,unsigned width,float clouds){
 if(width<16||width>8192||atmosphere.lut.size()!=size_t(AtmosphereState::LutWidth)*AtmosphereState::LutHeight)throw std::invalid_argument("Invalid sky panorama request.");
 HdrImage image;image.width=int(width);image.height=int(width/2);image.pixels.resize(size_t(image.width)*image.height*3);
 const unsigned W=AtmosphereState::LutWidth,H=AtmosphereState::LutHeight;
 ParallelChunks(size_t(image.height),8,[&](size_t begin,size_t end,size_t){
  for(size_t y=begin;y<end;++y){const double theta=(y+.5)/image.height*Pi,dy=std::cos(theta),s=std::sin(theta);
   for(int x=0;x<image.width;++x){const double phi=((x+.5)/image.width-.5)*2*Pi,dx=s*std::cos(phi),dz=s*std::sin(phi);
    // Inverse of AtmosphereLutDirection (the RT shader's PhysicalSky mapping).
    const double latitude=std::asin(std::clamp(dy,-1.,1.))/(Pi*.5),u=std::atan2(dz,dx)/(2*Pi)+.5,v=.5+.5*(latitude<0?-1:1)*std::sqrt(std::abs(latitude));
    const Rgb c=Bilinear(u*W-.5,v*H-.5,W,H,[&](unsigned px,unsigned py){const auto& t=atmosphere.lut[size_t(py)*W+px];return Rgb{t.x,t.y,t.z};});
    const auto cloudy=CloudySky(atmosphere,{float(c.r),float(c.g),float(c.b)},dx,dy,dz,clouds);
    const auto n=NightSky(atmosphere,dx,dy,dz);const float clear=1-.9f*clouds;const size_t i=(size_t(y)*image.width+x)*3;image.pixels[i]=cloudy.x+n.x*clear;image.pixels[i+1]=cloudy.y+n.y*clear;image.pixels[i+2]=cloudy.z+n.z*clear;}}});
 return image;
}
std::vector<DirectX::XMFLOAT4> HdriSkyLut(const HdrImage& image,unsigned width,unsigned height,float intensity,float rotation){
 Check(image);if(width<2||height<2||!std::isfinite(intensity)||intensity<0||!std::isfinite(rotation))throw std::invalid_argument("Invalid HDRI sky request.");
 std::vector<DirectX::XMFLOAT4> lut(size_t(width)*height);const double turn=double(rotation)*Pi/180;
 ParallelChunks(size_t(height),8,[&](size_t begin,size_t end,size_t){
  for(size_t y=begin;y<end;++y)for(unsigned x=0;x<width;++x){
   const double u=(x+.5)/width,v=(y+.5)/height,s=v-.5,latitude=(s<0?-1:1)*(4*s*s)*Pi*.5,azimuth=(u-.5)*2*Pi-turn;
   const Rgb c=SampleEquirect(image,std::cos(latitude)*std::cos(azimuth),std::sin(latitude),std::cos(latitude)*std::sin(azimuth));
   lut[size_t(y)*width+x]={float(c.r*intensity),float(c.g*intensity),float(c.b*intensity),1};}});
 return lut;
}
std::vector<DirectX::XMFLOAT4> ResizeSkyLut(const std::vector<DirectX::XMFLOAT4>& lut,unsigned width,unsigned height,unsigned newWidth,unsigned newHeight){
 if(lut.size()!=size_t(width)*height||width<2||height<2||newWidth<2||newHeight<2)throw std::invalid_argument("Invalid sky LUT resize.");
 std::vector<DirectX::XMFLOAT4> result(size_t(newWidth)*newHeight);
 ParallelChunks(size_t(newHeight),8,[&](size_t begin,size_t end,size_t){
  for(size_t y=begin;y<end;++y)for(unsigned x=0;x<newWidth;++x){
   const Rgb c=Bilinear((x+.5)/newWidth*width-.5,(y+.5)/newHeight*height-.5,width,height,[&](unsigned px,unsigned py){const auto& t=lut[size_t(py)*width+px];return Rgb{t.x,t.y,t.z};});
   result[size_t(y)*newWidth+x]={float(c.r),float(c.g),float(c.b),1};}});
 return result;
}
HdrImage TransformHdri(const HdrImage& image,float intensity,float rotation){
 Check(image);if(!std::isfinite(intensity)||intensity<0||!std::isfinite(rotation))throw std::invalid_argument("Invalid HDRI transform.");
 HdrImage result=image;const int shift=int(std::lround(double(rotation)/360*image.width));
 for(int y=0;y<image.height;++y)for(int x=0;x<image.width;++x){const int sx=((x-shift)%image.width+image.width)%image.width;/* same direction as HdriSkyLut */for(int c=0;c<3;++c)result.pixels[(size_t(y)*image.width+x)*3+c]=image.pixels[(size_t(y)*image.width+sx)*3+c]*intensity;}
 return result;
}
}
