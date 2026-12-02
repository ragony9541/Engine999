// RT cinema, scene side (Engine/renderer/scene/Cinema.h): aperture shapes for depth of field and the volumetric cloud
// layer with its sun shadow. Methods: polygonal / cat-eye apertures as in real lenses (optical vignetting clips the
// entrance pupil by a second circle that moves out with the image position); clouds after Schneider, "The Real-time
// Volumetric Cloudscapes of Horizon Zero Dawn" (SIGGRAPH 2015): a 2D coverage field shaped by a height profile and
// eroded by 3D noise, Beer-Lambert light marching toward the sun with a powder term and a two-lobe Henyey-Greenstein phase.
//
// cinemaBokeh: blades (0 round), blade rotation (rad), cat-eye strength, squeeze (bokeh height / width)
// cloudOptions: enabled (coverage 0..1, 0 = off), density scale, shadow strength, wind offset x (m)
// cloudLayer: wind offset z (m), time (s), base altitude (m), thickness (m)

// Aperture sample in units of the aperture radius (x right, y up). ndc: the pixel's position (-1..1) for the cat eye.
float2 ApertureSample(inout uint seed,float2 ndc){
 float2 d=0;
 [loop]for(uint attempt=0;attempt<4;++attempt){
  [branch]if(cinemaBokeh.x>=3){const float n=cinemaBokeh.x,k=floor(Random(seed)*n),a0=k*6.2831853/n+cinemaBokeh.y,a1=a0+6.2831853/n;
   float u=Random(seed),v=Random(seed);if(u+v>1){u=1-u;v=1-v;}d=float2(cos(a0),sin(a0))*u+float2(cos(a1),sin(a1))*v;}
  else{const float r=sqrt(Random(seed)),a=6.2831853*Random(seed);d=float2(cos(a),sin(a))*r;}
  d.x/=max(cinemaBokeh.w,1e-3);
  // Optical vignetting: the rear element clips the pupil from the outside, so off-axis bokeh becomes a cat's eye
  // (lemon) whose long side runs around the image centre.
  const float2 centre=-ndc*cinemaBokeh.z*1.1;if(cinemaBokeh.z<=0||dot(d-centre,d-centre)<=1)return d;
 }
 return d*.5;
}

// --- Volumetric clouds ---
float CloudHash(float3 p){p=frac(p*.1031);p+=dot(p,p.zyx+31.32);return frac((p.x+p.y)*p.z);}
float CloudNoise(float3 p){const float3 i=floor(p),f=frac(p),u=f*f*(3-2*f);
 return lerp(lerp(lerp(CloudHash(i),CloudHash(i+float3(1,0,0)),u.x),lerp(CloudHash(i+float3(0,1,0)),CloudHash(i+float3(1,1,0)),u.x),u.y),
             lerp(lerp(CloudHash(i+float3(0,0,1)),CloudHash(i+float3(1,0,1)),u.x),lerp(CloudHash(i+float3(0,1,1)),CloudHash(i+float3(1,1,1)),u.x),u.y),u.z);}
float CloudNoise2(float2 p){const float2 i=floor(p),f=frac(p),u=f*f*(3-2*f);const float3 b=float3(i,17.31);
 return lerp(lerp(CloudHash(b),CloudHash(b+float3(1,0,0)),u.x),lerp(CloudHash(b+float3(0,1,0)),CloudHash(b+float3(1,1,0)),u.x),u.y);}
bool CloudsOn(){return cloudOptions.x>0&&cloudLayer.w>0;}
float3 CloudWindPosition(float3 p){return p+float3(cloudOptions.w,0,cloudLayer.x);}
// Coverage of the column above a ground position, 0..1 (weather map: four octaves of value noise over ~10 km).
float CloudCoverage(float2 xz){float2 q=xz/3200;float n=0,a=.5;[loop]for(uint o=0;o<4;++o){n+=CloudNoise2(q)*a;q=q*2.03+float2(13.1,7.7);a*=.5;}
 // Value-noise fbm clusters around 0.5: spread it to ~0..1 first so the coverage reads as the cloudy fraction of the sky.
 const float spread=saturate((n/.9375-.28)/.44),coverage=cloudOptions.x;return saturate((spread-(1-coverage))*3.5);}
// Height in the layer 0..1 -> rounded-bottom, anvil-free cumulus profile.
float CloudProfile(float h){return saturate(h*5)*saturate((1-h)*1.8)*(1-.35*h);}
float CloudShape(float3 p){const float h=(p.y-cloudLayer.z)/cloudLayer.w;if(h<=0||h>=1)return 0;const float3 q=CloudWindPosition(p);return saturate((CloudCoverage(q.xz)+CloudProfile(h)-1)*2.5);} // dense columns reach higher: rounded domes, not extruded walls
// Full density (extinction per metre) with 3D erosion for camera rays.
float CloudDensity(float3 p){float shape=CloudShape(p);[branch]if(shape<=.01)return 0;
 float3 q=CloudWindPosition(p)/650+float3(0,cloudLayer.y*.002,0);float detail=CloudNoise(q)*.55+CloudNoise(q*2.7)*.3+CloudNoise(q*6.1)*.15;
 return saturate((shape-(1-detail)*.45)*2.2)*.035*cloudOptions.y;}
float CloudPhase(float cosine,float g){return (1-g*g)/(12.5663706*pow(max(1+g*g-2*g*cosine,1e-5),1.5));}
// Ray segment through the layer: false when the ray never enters it within maxDistance.
bool CloudSegment(float3 origin,float3 direction,float maxDistance,out float t0,out float t1){
 const float bottom=cloudLayer.z,top=cloudLayer.z+cloudLayer.w;t0=0;t1=0;
 if(abs(direction.y)<1e-4){if(origin.y<bottom||origin.y>top)return false;t1=maxDistance;return true;}
 float a=(bottom-origin.y)/direction.y,b=(top-origin.y)/direction.y;t0=max(min(a,b),0);t1=min(max(a,b),maxDistance);return t1>t0;}
// Sunlight transmittance through the layer from p (cheap: coverage x profile only, 4 steps). 1 without clouds.
float CloudShadow(float3 p){
 [branch]if(!CloudsOn()||sunDirection.y<=.01)return 1;float t0,t1;if(!CloudSegment(p,sunDirection.xyz,60000,t0,t1))return 1;
 const float dt=(t1-t0)/4;float depth=0;[loop]for(uint k=0;k<4;++k)depth+=CloudShape(p+sunDirection.xyz*(t0+dt*(k+.5)));
 return lerp(1,exp(-depth*dt*.02*cloudOptions.y),cloudOptions.z);}
// Camera-ray clouds over the sky: rgb in-scattered radiance, a transmittance of what lies behind (sky, sun).
float4 CloudMarch(float3 origin,float3 direction,inout uint seed){
 [branch]if(!CloudsOn())return float4(0,0,0,1);float t0,t1;if(!CloudSegment(origin,direction,80000,t0,t1))return float4(0,0,0,1);
 const uint steps=40;const float dt=(t1-t0)/steps,cosine=dot(direction,sunDirection.xyz);
 const float phase=lerp(CloudPhase(cosine,.65),CloudPhase(cosine,-.25),.35);
 const float3 sun=sunIrradiance.w>.5?sunIrradiance.rgb:0,ambient=Sky(float3(0,1,0))*.9+Sky(normalize(float3(direction.x,.05,direction.z)))*.3;
 float transmittance=1;float3 light=0;float t=t0+dt*Random(seed);
 [loop]for(uint i=0;i<steps&&transmittance>.01;++i,t+=dt){
  const float3 p=origin+direction*t;const float sigma=CloudDensity(p);[branch]if(sigma<=0)continue;
  // Light march toward the sun: 4 growing steps (shape only), then Beer with a powder darkening of thin edges.
  float depth=0,step=40;float3 q=p;[loop]for(uint k=0;k<4;++k){q+=sunDirection.xyz*step;depth+=CloudShape(q)*.035*cloudOptions.y*step;step*=2;}
  // Multiple scattering (Wrenninge et al. 2013 octaves): later orders see less extinction and a flatter phase.
  const float beer=exp(-depth*.35)+.45*exp(-depth*.1)+.2*exp(-depth*.035),powder=1-exp(-sigma*120);
  const float h=saturate((p.y-cloudLayer.z)/cloudLayer.w);
  const float3 scattering=sun*lerp(phase,.0796,.3)*beer*lerp(.6,1,powder)+ambient*(.45+.55*h)*.6;
  const float extinction=exp(-sigma*dt);light+=transmittance*scattering*(1-extinction);transmittance*=extinction;
 }
 // Far clouds fade into the horizon haze.
 const float fade=exp(-t0/45000);return float4(light*fade,lerp(1,transmittance,fade));
}
