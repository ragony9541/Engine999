// RT cinema, image side (Engine/renderer/scene/Cinema.h): looks, film-stock styles and grain, and the lens (vignetting,
// radial distortion, lateral chromatic aberration, flare ghosts and halo, anamorphic streaks). Independent implementation:
// ghosts follow the usual screen-space approximation of internal reflections (images mirrored through the optical centre
// at different magnifications, Chapman's "pseudo lens flare" idea); vignetting is cos^4 natural falloff plus a mechanical term;
// distortion is the one-term Brown-Conrady radial model, zoomed so the frame stays filled.
//
// cinemaLook: look, film, film strength, grain   cinemaLens: vignette, distortion k1, aberration, time (s)
// cinemaFlare: ghost strength, streak strength, warmth (-1 blue .. 1 warm), aperture f-number

struct LookStyle{float exposure,saturation,highlights,lift,warmth,contrast;float3 shadowTint,highlightTint;};
// Looks: 0 natural (identity), 1 vivid, 2 daylight, 3 summer, 4 golden hour, 5 teal & orange, 6 bleach bypass,
// 7 cross process, 8 game. Values chosen for this engine's filmic curve (not taken from any shader pack).
LookStyle LookOf(uint look){
 LookStyle s;s.exposure=0;s.saturation=1;s.highlights=1;s.lift=0;s.warmth=0;s.contrast=1;s.shadowTint=1;s.highlightTint=1;
 [branch]switch(look){
  case 1:s.exposure=-.1;s.saturation=1.12;s.highlights=1.25;s.lift=.012;s.warmth=.35;s.contrast=1.06;s.shadowTint=float3(.96,1,1.05);s.highlightTint=float3(1.04,1.01,.95);break;
  case 2:s.exposure=-.05;s.saturation=1.08;s.highlights=1.2;s.lift=.01;s.warmth=.25;s.contrast=1.08;s.shadowTint=float3(.97,1,1.04);s.highlightTint=float3(1.03,1.01,.97);break;
  case 3:s.exposure=.1;s.saturation=1.1;s.highlights=1.15;s.lift=.015;s.warmth=.2;s.contrast=1.02;s.shadowTint=float3(.95,1,1.06);s.highlightTint=float3(1.04,1.02,.96);break;
  case 4:s.exposure=-.05;s.saturation=1.05;s.highlights=1.1;s.lift=.015;s.warmth=.8;s.contrast=1.03;s.shadowTint=float3(1,.98,.98);s.highlightTint=float3(1.09,1.0,.86);break;
  case 5:s.exposure=-.1;s.saturation=1.0;s.highlights=1.15;s.lift=.012;s.warmth=.2;s.contrast=1.12;s.shadowTint=float3(.86,1.0,1.08);s.highlightTint=float3(1.1,.99,.86);break;
  case 6:s.saturation=.55;s.highlights=1.05;s.contrast=1.3;break;
  case 7:s.exposure=-.05;s.saturation=1.2;s.highlights=1.1;s.lift=.02;s.contrast=1.18;s.shadowTint=float3(.9,.95,1.15);s.highlightTint=float3(1.02,1.08,.86);break;
  case 8:s.exposure=.05;s.saturation=1.14;s.highlights=1.15;s.lift=.03;s.warmth=.15;s.contrast=1.05;break;
 }
 return s;}
// Film styles (display-linear, after the tone curve): toe lift, contrast, saturation, warm or cool balance of highlights and
// shadows. 1 Portra (soft, warm skin), 2 Ektar (vivid, punchy), 3 Vision3 500T (daylight-balanced tungsten film: cool,
// soft), 4 Velvia (very saturated), 5 Provia (neutral, clean cool whites), 6 Eterna (muted cinema), 7 split tone (warm
// light, cool shade). Approximations from the stocks' published descriptions, no measured data.
float3 FilmStyle(float3 c,uint film){
 const float l=dot(c,float3(.2126,.7152,.0722));float toe=0,contrast=1,saturation=1;float3 shadows=1,highlights=1;
 [branch]switch(film){
  case 1:toe=.025;contrast=.92;saturation=.9;shadows=float3(.98,1,1.02);highlights=float3(1.05,1.0,.92);break;
  case 2:toe=.005;contrast=1.12;saturation=1.25;shadows=float3(.97,.99,1.05);highlights=float3(1.03,1,.97);break;
  case 3:toe=.03;contrast=.9;saturation=.85;shadows=float3(.92,1,1.1);highlights=float3(.96,1,1.06);break;
  case 4:toe=.0;contrast=1.15;saturation=1.4;shadows=float3(.95,.98,1.08);highlights=float3(1.02,1.02,.98);break;
  case 5:toe=.008;contrast=1.05;saturation=1.08;shadows=float3(.98,1,1.03);highlights=float3(.99,1,1.03);break;
  case 6:toe=.03;contrast=.88;saturation=.72;shadows=float3(.97,1.01,1.02);highlights=float3(1.01,1,.98);break;
  case 7:toe=.015;contrast=1.04;saturation=1;shadows=float3(.88,.98,1.12);highlights=float3(1.1,1.0,.86);break;
 }
 float3 r=lerp(shadows,highlights,smoothstep(.05,.7,l))*c;r=max(dot(r,float3(.2126,.7152,.0722))+(r-dot(r,float3(.2126,.7152,.0722)))*saturation,0);
 r=.18*pow(max(r,0)/.18,contrast);return toe+r*(1-toe);}
// Pre-curve part of the look (scene-linear): exposure, highlight expansion above middle grey, warm light / cool shade.
float3 LookScene(float3 c){[branch]if(cinemaLook.x<.5)return c;const LookStyle s=LookOf(uint(cinemaLook.x));c*=exp2(s.exposure);
 const float l=dot(c,float3(.2126,.7152,.0722));[branch]if(l>.18)c*=pow(l/.18,(s.highlights-1)*.35);
 const float sunlit=smoothstep(.08,.6,l);c*=lerp(lerp(1,float3(.97,1,1.04),s.warmth),lerp(1,float3(1.04,1,.94),s.warmth),sunlit);return c;}
// Post-curve part (display-linear 0..1): tints, saturation, contrast and lifted blacks, then the film style and grain.
float Hash12(float2 p){float3 q=frac(float3(p.xyx)*.1031);q+=dot(q,q.yzx+33.33);return frac((q.x+q.y)*q.z);}
float3 LookDisplay(float3 c,uint2 pixel){
 [branch]if(cinemaLook.x>.5){const LookStyle s=LookOf(uint(cinemaLook.x));const float l=dot(c,float3(.2126,.7152,.0722));
  c*=lerp(s.shadowTint,s.highlightTint,smoothstep(.1,.75,l));const float m=dot(c,float3(.2126,.7152,.0722));c=max(m+(c-m)*s.saturation,0);
  c=saturate(.18*pow(max(c,0)/.18,s.contrast));c=s.lift+c*(1-s.lift);}
 [branch]if(cinemaLook.y>.5&&cinemaLook.z>0)c=lerp(c,saturate(FilmStyle(c,uint(cinemaLook.y))),cinemaLook.z);
 // Grain: luminance noise, strongest in the mid tones, a new pattern every frame (two hashes summed = softer than white noise).
 [branch]if(cinemaLook.w>0){const float l=dot(c,float3(.2126,.7152,.0722));const float2 seed=float2(pixel)+frac(cinemaLens.w*7.31)*1013.;
  const float n=(Hash12(seed)+Hash12(seed*1.37+17.7))-1;c=max(c+n*cinemaLook.w*.09*(.25+3*l*(1-l)),0);}
 return c;}

// --- Lens ---
// Barrel (k1 > 0) or pincushion distortion of the output position, zoomed so the corners stay inside the frame.
float2 LensSourceUv(float2 uv,float k1,float scale){const float aspect=counts.z/counts.w;float2 p=(uv-.5)*float2(aspect,1);
 const float corner=dot(float2(aspect,1)*.5,float2(aspect,1)*.5),zoom=1/(1+max(k1,0)*corner);p*=zoom*scale;p*=1+k1*dot(p,p);return p/float2(aspect,1)+.5;}
float3 HdrBilinear(float2 uv){const float2 pixel=uv*counts.zw-.5;const int2 p=int2(floor(pixel)),limit=int2(counts.zw)-1;const float2 f=frac(pixel);
 return lerp(lerp(PostHdr(uint2(clamp(p,0,limit))),PostHdr(uint2(clamp(p+int2(1,0),0,limit))),f.x),lerp(PostHdr(uint2(clamp(p+int2(0,1),0,limit))),PostHdr(uint2(clamp(p+1,0,limit))),f.x),f.y);}
// The scene image through the lens: distortion and lateral chromatic aberration (red magnified, blue reduced).
float3 LensHdr(uint2 pixel){
 const float k1=cinemaLens.y,aberration=cinemaLens.z;[branch]if(k1==0&&aberration==0)return PostHdr(pixel);
 const float2 uv=(float2(pixel)+.5)/counts.zw;[branch]if(aberration==0)return HdrBilinear(LensSourceUv(uv,k1,1));
 return float3(HdrBilinear(LensSourceUv(uv,k1,1+aberration)).r,HdrBilinear(LensSourceUv(uv,k1,1)).g,HdrBilinear(LensSourceUv(uv,k1,1-aberration)).b);}
// Natural cos^4 falloff (stronger with a short focal length / wide open aperture through the strength) and a soft mechanical edge.
float Vignette(float2 uv){[branch]if(cinemaLens.x<=0)return 1;const float aspect=counts.z/counts.w;const float2 p=(uv-.5)*float2(aspect,1)*2/sqrt(aspect*aspect+1);
 const float r2=dot(p,p),cos2=1/(1+r2*.6);const float wide=saturate(2.8/max(cinemaFlare.w,.7));
 return lerp(1,cos2*cos2*(1-smoothstep(.55,1.15,r2)*.35*wide),cinemaLens.x);}
// Flare: ghosts of bright areas mirrored through the centre at several magnifications (each with its coating tint and an
// aperture-shaped falloff), a halo ring, and for anamorphic lenses a long horizontal streak. Uses the bloom pyramid (HDR,
// exposed and thresholded) so only highlights flare.
float3 LensFlare(float2 uv){
 float3 result=0;[branch]if(cinemaFlare.x>0){
  const float scales[5]={-.55,-1.25,.42,-.28,1.7};const float3 tints[5]={float3(1,.55,.25),float3(.3,.6,1),float3(.6,1,.45),float3(1,.35,.6),float3(.45,.7,1)};
  const float3 warm=cinemaFlare.z>0?lerp(1,float3(1.15,.95,.7),cinemaFlare.z):lerp(1,float3(.7,.9,1.2),-cinemaFlare.z);
  [loop]for(uint i=0;i<5;++i){const float2 g=.5+(uv-.5)*scales[i];const float edge=saturate(1-length(g-.5)*1.7);
   result+=BloomAt(1,g)*tints[i]*warm*edge*edge*(.022/(1+i*.35));}
  // Halo: the image of the light ring at a fixed distance from the centre.
  const float2 toCentre=normalize(.5-uv+1e-5)*.36;const float ringMask=pow(saturate(1-abs(length(uv-.5)-.36)*5),3);result+=BloomAt(2,uv+toCentre)*warm*ringMask*.03;
  result*=cinemaFlare.x;}
 [branch]if(cinemaFlare.y>0){float3 streak=0;[loop]for(int k=-10;k<=10;++k)streak+=BloomAt(2,uv+float2(k*.025,0))*exp(-abs(k)*.22);result+=streak*float3(.35,.55,1)*(.02*cinemaFlare.y);}
 return result;}
