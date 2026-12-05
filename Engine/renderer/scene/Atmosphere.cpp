#include "Atmosphere.h"
#include "Engine/core/Parallel.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>
namespace e999 {
namespace {
constexpr double Pi=3.14159265358979323846,GroundRadius=6360e3,TopRadius=6420e3,ViewerAltitude=2;
// Hillaire 2020 "A Scalable and Production Ready Sky and Atmosphere Rendering Technique" (Earth).
constexpr double RayleighScattering[3]={5.802e-6,13.558e-6,33.1e-6},MieScattering=3.996e-6,MieExtinction=4.40e-6,OzoneAbsorption[3]={.650e-6,1.881e-6,.085e-6};
constexpr double RayleighHeight=8000,MieHeight=1200,MieG=.8,GroundAlbedo=.3,SolarIrradiance=3.2;
constexpr double SolarColor[3]={1.0,.97,.93},NightRadiance[3]={.0004,.0006,.0012};
struct Vec{double x,y,z;};
double Dot(Vec a,Vec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
// Distance along d from p to the sphere of radius r (outer intersection), or -1.
double SphereExit(Vec p,Vec d,double r){double b=Dot(p,d),c=Dot(p,p)-r*r,disc=b*b-c;if(disc<0)return -1;return -b+std::sqrt(disc);}
double GroundHit(Vec p,Vec d){double b=Dot(p,d),c=Dot(p,p)-GroundRadius*GroundRadius,disc=b*b-c;if(disc<0||b>0)return -1;double t=-b-std::sqrt(disc);return t>0?t:-1;}
struct Extinction{double value[3];};
Extinction ExtinctionAt(double height,double haze){double r=std::exp(-height/RayleighHeight),m=std::exp(-height/MieHeight)*haze,o=std::max(0.,1-std::abs(height-25000)/15000);Extinction e;for(int c=0;c<3;++c)e.value[c]=RayleighScattering[c]*r+MieExtinction*m+OzoneAbsorption[c]*o;return e;}
// Transmittance from p towards the sun (0 when the planet blocks it).
void SunTransmittance(Vec p,Vec sun,double haze,double out[3]){
 if(GroundHit(p,sun)>0){out[0]=out[1]=out[2]=0;return;}
 const double length=SphereExit(p,sun,TopRadius);double depth[3]{};const int steps=12;
 for(int i=0;i<steps;++i){double t=(i+.5)/steps*length;Vec q{p.x+sun.x*t,p.y+sun.y*t,p.z+sun.z*t};auto e=ExtinctionAt(std::sqrt(Dot(q,q))-GroundRadius,haze);for(int c=0;c<3;++c)depth[c]+=e.value[c]*length/steps;}
 for(int c=0;c<3;++c)out[c]=std::exp(-depth[c]);
}
// Multiple scattering (Hillaire 2020, section 5.5): Psi_ms(height, sun cosine) = second-order isotropic
// scattering times 1/(1 - f_ms), the geometric series of all higher orders. Single scattering alone gave a
// sky about 7% of the sun on a horizontal plane at 45 degrees (clear sky is 15-20%), so shade under trees
// and in street canyons was nearly black. Per unit solar irradiance; in-scattering adds sigma_s * Psi_ms.
constexpr int MsHeights=24,MsCosines=32;
struct MultipleScattering{std::vector<double> lut;
 double At(double height,double cosine,int c)const{
  const double h=std::clamp(height/(TopRadius-GroundRadius),0.,1.)*(MsHeights-1),m=std::clamp(cosine*.5+.5,0.,1.)*(MsCosines-1);
  const int h0=std::min(int(h),MsHeights-2),m0=std::min(int(m),MsCosines-2);const double fh=h-h0,fm=m-m0;
  auto v=[&](int a,int b){return lut[(size_t(a)*MsCosines+b)*3+c];};
  return (v(h0,m0)*(1-fm)+v(h0,m0+1)*fm)*(1-fh)+(v(h0+1,m0)*(1-fm)+v(h0+1,m0+1)*fm)*fh;}};
MultipleScattering ComputeMultipleScattering(double haze){
 MultipleScattering ms;ms.lut.assign(size_t(MsHeights)*MsCosines*3,0);constexpr int Directions=64,Steps=20;
 ParallelChunks(size_t(MsHeights)*MsCosines,8,[&](size_t begin,size_t end,size_t){
  for(size_t cell=begin;cell<end;++cell){
   const double height=double(cell/MsCosines)/(MsHeights-1)*(TopRadius-GroundRadius),cosine=double(cell%MsCosines)/(MsCosines-1)*2-1;
   const Vec origin{0,GroundRadius+std::max(height,1.),0},sun{std::sqrt(std::max(0.,1-cosine*cosine)),cosine,0};
   double second[3]{},transfer[3]{};
   for(int k=0;k<Directions;++k){ // Fibonacci sphere
    const double z=1-2*(k+.5)/Directions,r=std::sqrt(std::max(0.,1-z*z)),phi=k*2.39996322972865332;const Vec d{r*std::cos(phi),z,r*std::sin(phi)};
    const double ground=GroundHit(origin,d),length=ground>0?ground:SphereExit(origin,d,TopRadius);if(length<=0)continue;
    double depth[3]{},l[3]{},f[3]{};
    for(int i=0;i<Steps;++i){const double t=(i+.5)/Steps*length,dt=length/Steps;const Vec q{origin.x+d.x*t,origin.y+d.y*t,origin.z+d.z*t};const double h=std::sqrt(Dot(q,q))-GroundRadius;
     const auto e=ExtinctionAt(h,haze);double sunT[3];SunTransmittance(q,sun,haze,sunT);
     for(int c=0;c<3;++c){const double view=std::exp(-(depth[c]+e.value[c]*dt*.5)),scattering=RayleighScattering[c]*std::exp(-h/RayleighHeight)+MieScattering*std::exp(-h/MieHeight)*haze;
      l[c]+=view*scattering*sunT[c]/(4*Pi)*dt;f[c]+=view*scattering*dt;depth[c]+=e.value[c]*dt;}}
    if(ground>0){const Vec g{origin.x+d.x*ground,origin.y+d.y*ground,origin.z+d.z*ground};const double up=std::max(0.,Dot(g,sun)/std::sqrt(Dot(g,g)));double sunT[3];SunTransmittance(g,sun,haze,sunT);
     for(int c=0;c<3;++c)l[c]+=std::exp(-depth[c])*GroundAlbedo/Pi*sunT[c]*up;}
    for(int c=0;c<3;++c){second[c]+=l[c]/Directions;transfer[c]+=f[c]/Directions;} // sphere average = integral * isotropic phase 1/(4 pi)
   }
   for(int c=0;c<3;++c)ms.lut[cell*3+c]=second[c]/(1-std::min(transfer[c],.95));
  }});
 return ms;
}
}
void ValidateAtmosphere(const AtmosphereSettings& s){
 auto in=[](float v,float lo,float hi){return std::isfinite(v)&&v>=lo&&v<=hi;};
 if(!in(s.timeOfDay,0,24)||!in(s.azimuth,0,360)||!in(s.latitude,-89,89)||!in(s.sunIntensity,0,100)||!in(s.haze,0,10)||!in(s.sunSize,.1f,5)||!in(s.clouds,0,1)||!in(s.dayOfYear,1,366)||!in(s.stars,0,2))
  throw std::invalid_argument("RT sky: time_of_day 0..24, sun_azimuth 0..360, latitude -89..89, sun_intensity 0..100, sky_haze 0..10, sun_size 0.1..5, clouds 0..1, day_of_year 1..366, stars 0..2.");
}
DirectX::XMFLOAT3 SunDirection(float timeOfDay,float azimuth,float latitude){
 // Declination of early May. East/North/Up from the hour angle, then rotate the path about +Y.
 const double declination=15*Pi/180,hour=(double(timeOfDay)-12)*15*Pi/180,phi=double(latitude)*Pi/180;
 const double east=-std::cos(declination)*std::sin(hour),north=std::sin(declination)*std::cos(phi)-std::cos(declination)*std::cos(hour)*std::sin(phi),up=std::sin(declination)*std::sin(phi)+std::cos(declination)*std::cos(hour)*std::cos(phi);
 const double a=double(azimuth)*Pi/180,x=east*std::cos(a)+north*std::sin(a),z=-east*std::sin(a)+north*std::cos(a),length=std::sqrt(x*x+up*up+z*z);
 return {float(x/length),float(up/length),float(z/length)};
}
namespace {
DirectX::XMFLOAT3 PathDirection(double declination,double timeOfDay,float azimuth,float latitude){
 const double hour=(timeOfDay-12)*15*Pi/180,phi=double(latitude)*Pi/180;
 const double east=-std::cos(declination)*std::sin(hour),north=std::sin(declination)*std::cos(phi)-std::cos(declination)*std::cos(hour)*std::sin(phi),up=std::sin(declination)*std::sin(phi)+std::cos(declination)*std::cos(hour)*std::cos(phi);
 const double a=double(azimuth)*Pi/180,x=east*std::cos(a)+north*std::sin(a),z=-east*std::sin(a)+north*std::cos(a),length=std::sqrt(x*x+up*up+z*z);
 return {float(x/length),float(up/length),float(z/length)};}
double SolarDeclination(float dayOfYear){return 23.44*Pi/180*std::sin(2*Pi*(284+double(dayOfYear))/365);}
double MoonPhase(float dayOfYear){const double cycle=(double(dayOfYear)-6.)/29.530589;return cycle-std::floor(cycle);} // 0 new, .5 full
unsigned HashCell(int x,int y,int z){unsigned h=unsigned(x)*73856093u^unsigned(y)*19349663u^unsigned(z)*83492791u;h^=h>>13;h*=0x5bd1e995u;h^=h>>15;return h;}
double Unit(unsigned h){return double(h&0xffffffu)/16777215.0;}
}
DirectX::XMFLOAT3 SunDirection(float timeOfDay,float azimuth,float latitude,float dayOfYear){return PathDirection(SolarDeclination(dayOfYear),timeOfDay,azimuth,latitude);}
DirectX::XMFLOAT3 MoonDirection(float timeOfDay,float azimuth,float latitude,float dayOfYear,float& litFraction){
 const double phase=MoonPhase(dayOfYear);litFraction=float(.5-.5*std::cos(2*Pi*phase));
 // The moon trails the sun by phase x 24 h and sits on the opposite side of the sky's declination when full.
 const double declination=SolarDeclination(dayOfYear)*std::cos(2*Pi*phase),time=std::fmod(double(timeOfDay)-phase*24+48,24.);
 return PathDirection(declination,time,azimuth,latitude);}
DirectX::XMFLOAT3 NightSky(const AtmosphereState& a,double x,double y,double z){
 const double strength=double(a.night)*a.stars;if(strength<=0||y<-.02)return {0,0,0};
 // Turn the direction with the sky about the celestial pole (tilted towards +Z by the latitude stored in starAngle's frame).
 const double c=std::cos(a.starAngle),s=std::sin(a.starAngle);const double rx=x*c-z*s,rz=x*s+z*c,ry=y;
 const double horizon=std::clamp((y+.02)/.12,0.,1.); // extinction near the horizon
 double r=0,g=0,b=0;
 // Stars are drawn per pixel by the sky shaders (Shaders/common/NightStars.hlsli); here only a faint unresolved glow.
 r+=.0004;g+=.00042;b+=.0005;
 // Milky Way: a soft band around a tilted great circle with dust lanes and a brighter core.
 {const double gx=.42,gy=.82,gz=-.39,along=rx*gx+ry*gy+rz*gz,band=std::exp(-along*along/(.17*.17));
  if(band>.002){const double n=.5+.5*std::sin(rx*23+std::sin(rz*17))*std::cos(rz*19+ry*13),dust=.55+.45*std::sin(rx*41+rz*37+ry*29),core=std::exp(-((rx+.6)*(rx+.6)+(rz-.5)*(rz-.5))*2.2);
   const double glow=band*(.35+.65*n)*dust*(1+2.5*core)*.006;r+=glow*1.05;g+=glow;b+=glow*1.1;}}
 const double k=strength*horizon;return {float(r*k),float(g*k),float(b*k)};}
DirectX::XMFLOAT3 AtmosphereLutDirection(unsigned x,unsigned y){
 const double u=(x+.5)/AtmosphereState::LutWidth,v=(y+.5)/AtmosphereState::LutHeight,s=v-.5,latitude=(s<0?-1:1)*(4*s*s)*Pi*.5,azimuth=(u-.5)*2*Pi;
 return {float(std::cos(latitude)*std::cos(azimuth)),float(std::sin(latitude)),float(std::cos(latitude)*std::sin(azimuth))};
}
AtmosphereState ComputeAtmosphere(const AtmosphereSettings& s){
 ValidateAtmosphere(s);AtmosphereState state;state.sunDirection=SunDirection(s.timeOfDay,s.azimuth,s.latitude,s.dayOfYear);state.sunCosine=float(std::cos(double(s.sunSize)*.5*Pi/180));
 const Vec sun{state.sunDirection.x,state.sunDirection.y,state.sunDirection.z},origin{0,GroundRadius+ViewerAltitude,0};const double haze=s.haze,irradiance=SolarIrradiance*s.sunIntensity;
 {double t[3];SunTransmittance(origin,sun,haze,t);state.sunIrradiance={float(irradiance*SolarColor[0]*t[0]),float(irradiance*SolarColor[1]*t[1]),float(irradiance*SolarColor[2]*t[2])};}
 const auto multiple=ComputeMultipleScattering(haze);
 state.lut.resize(size_t(AtmosphereState::LutWidth)*AtmosphereState::LutHeight);
 // Single + multiple scattering of one light (the sun, or the moon at night) into the LUT; first = true writes, else adds.
 auto scatter=[&](const Vec& sun,double irradiance,bool first){
 ParallelChunks(state.lut.size(),256,[&](size_t begin,size_t end,size_t){
  for(size_t texel=begin;texel<end;++texel){
   const auto dir=AtmosphereLutDirection(unsigned(texel%AtmosphereState::LutWidth),unsigned(texel/AtmosphereState::LutWidth));const Vec d{dir.x,dir.y,dir.z};
   const double ground=GroundHit(origin,d),length=ground>0?ground:SphereExit(origin,d,TopRadius),mu=Dot(d,sun);
   const double rayleighPhase=3/(16*Pi)*(1+mu*mu),miePhase=3/(8*Pi)*((1-MieG*MieG)*(1+mu*mu))/((2+MieG*MieG)*std::pow(1+MieG*MieG-2*MieG*mu,1.5));
   double radiance[3]{},depth[3]{};const int steps=40;
   for(int i=0;i<steps;++i){
    // Quadratic spacing concentrates samples near the viewer, where density is highest.
    const double t0=length*double(i*i)/(steps*steps),t1=length*double((i+1)*(i+1))/(steps*steps),t=(t0+t1)*.5,dt=t1-t0;
    const Vec q{origin.x+d.x*t,origin.y+d.y*t,origin.z+d.z*t};const double height=std::sqrt(Dot(q,q))-GroundRadius;
    const auto e=ExtinctionAt(height,haze);const double rayleigh=std::exp(-height/RayleighHeight),mie=std::exp(-height/MieHeight)*haze;double sunT[3];SunTransmittance(q,sun,haze,sunT);
    const double sunCosine=Dot(q,sun)/std::sqrt(Dot(q,q));
    for(int c=0;c<3;++c){const double view=std::exp(-(depth[c]+e.value[c]*dt*.5));radiance[c]+=view*((RayleighScattering[c]*rayleigh*rayleighPhase+MieScattering*mie*miePhase)*sunT[c]+(RayleighScattering[c]*rayleigh+MieScattering*mie)*multiple.At(height,sunCosine,c))*irradiance*SolarColor[c]*dt;depth[c]+=e.value[c]*dt;}
   }
   if(ground>0){const Vec g{origin.x+d.x*ground,origin.y+d.y*ground,origin.z+d.z*ground};const double up=std::max(0.,Dot(g,sun)/std::sqrt(Dot(g,g)));double sunT[3];SunTransmittance(g,sun,haze,sunT);
    for(int c=0;c<3;++c)radiance[c]+=std::exp(-depth[c])*GroundAlbedo/Pi*irradiance*SolarColor[c]*sunT[c]*up;}
   const double night=first?std::clamp(d.y*4+.25,0.,1.):0.;auto& v=state.lut[texel];
   if(first)v={0,0,0,1};v.x+=float(radiance[0]+NightRadiance[0]*night);v.y+=float(radiance[1]+NightRadiance[1]*night);v.z+=float(radiance[2]+NightRadiance[2]*night);
  }});};
 scatter(sun,irradiance,true);
 // Night: darkness from the sun's depression (full night 10 degrees below), the moon and its light, the turning star field.
 state.night=float(std::clamp((.02-double(state.sunDirection.y))/.19,0.,1.));state.stars=s.stars;
 state.starAngle=float(std::fmod((double(s.timeOfDay)/24+double(s.dayOfYear)/365.25)*2*Pi,2*Pi));
 {float lit=0;state.moonDirection=MoonDirection(s.timeOfDay,s.azimuth,s.latitude,s.dayOfYear,lit);state.moonPhase=lit;
  if(s.moon&&state.sunDirection.y<-.02f&&state.moonDirection.y>0){
   const Vec moon{state.moonDirection.x,state.moonDirection.y,state.moonDirection.z};double t[3];SunTransmittance(origin,moon,haze,t);
   // Moonlight for games: about 3% of the sun when full (the real moon is far darker), cool white, fading in with the night.
   constexpr double MoonColor[3]{.72,.82,1.0};const double k=irradiance*.03*(.15+.85*lit)*state.night;
   state.sunDirection=state.moonDirection;state.sunIrradiance={float(k*MoonColor[0]*t[0]),float(k*MoonColor[1]*t[1]),float(k*MoonColor[2]*t[2])};state.moonLight=true;
   // Moonlit sky: the moon's light scattered by the same atmosphere (a dim blue sky around a bright moon).
   scatter(moon,k,false);}}
 // Below the horizon a 2 m viewer sees ground a few metres away, so sky and ground met in a hard line (both
 // renderers sample this LUT). Fade from the horizon colour into the ground over ~15 degrees, like haze.
 const unsigned width=AtmosphereState::LutWidth,height=AtmosphereState::LutHeight,horizon=height/2;
 for(unsigned x=0;x<width;++x){const auto top=state.lut[size_t(horizon)*width+x];
  for(unsigned y=0;y<horizon;++y){const double down=-AtmosphereLutDirection(x,y).y,t=std::clamp(down/.26,0.,1.),w=t*t*(3-2*t);auto& v=state.lut[size_t(y)*width+x];
   v={float(top.x+(v.x-top.x)*w),float(top.y+(v.y-top.y)*w),float(top.z+(v.z-top.z)*w),1};}}
 // Overcast (clouds above 0.5, rain / snow weather): the deck hides the sun, so direct light and the cloud tops' sun term
 // fade (15% left under full cover) and the sky behind the gaps turns grey and dimmer.
 {const double t=std::clamp((double(s.clouds)-.5)/.5,0.,1.),overcast=t*t*(3-2*t);
  if(overcast>0){const float direct=float(1-.85*overcast),grey=float(.65*overcast),dim=float(1-.35*overcast);
   state.sunIrradiance={state.sunIrradiance.x*direct,state.sunIrradiance.y*direct,state.sunIrradiance.z*direct};
   for(auto& v:state.lut){const float l=(v.x+v.y+v.z)/3;v={(v.x+(l-v.x)*grey)*dim,(v.y+(l-v.y)*grey)*dim,(v.z+(l-v.z)*grey)*dim,1};}}}
 return state;
}
}
