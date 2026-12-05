#ifndef E999_WEATHER_HLSLI
#define E999_WEATHER_HLSLI
// Weather shared by both renderers (Shaders/raster/Cube.hlsl keeps a copy: it is compiled alone at run time).
// Surfaces: wet darkening and gloss, puddles with rain ripples on flat ground, snow on faces turned up.
// Precipitation: falling rain streaks / snow flakes on vertical cylinders around the eye (parallax layers),
// hidden behind scene depth. graphics.rain / snow / wetness / snow_cover / puddles (Docs/GraphicsReference.md).
// WEATHER_COVERED(p): true when world point p is under a roof (no rain falls there). Each renderer defines it before this file.
#ifndef WEATHER_COVERED
#define WEATHER_COVERED(p) false
#endif
float WeatherHash(float2 p){p=frac(p*float2(443.897,441.423));p+=dot(p,p.yx+19.19);return frac((p.x+p.y)*p.x);}
float WeatherNoise(float2 p){const float2 i=floor(p);float2 f=frac(p);f=f*f*(3-2*f);
    return lerp(lerp(WeatherHash(i),WeatherHash(i+float2(1,0)),f.x),lerp(WeatherHash(i+float2(0,1)),WeatherHash(i+float2(1,1)),f.x),f.y);}
// Rain ripples on standing water: rings from random drops in small cells, as an xz slope.
float2 RainRipples(float2 p,float time,float rain){
    float2 slope=0;
    [loop]for(int layer=0;layer<2;++layer){
        const float2 q=p*(layer?4.1:2.7)+layer*17.3,cell=floor(q),f=frac(q);
        [loop]for(int k=0;k<9;++k){const int x=k%3-1,y=k/3-1;
            const float2 c=cell+float2(x,y);const float h=WeatherHash(c),cycle=time*(.9+.5*h)+h,t=frac(cycle);
            if(WeatherHash(c+floor(cycle)*1.37)>rain)continue; // this cell has a drop in this cycle
            const float2 d=f-(float2(x,y)+float2(WeatherHash(c+3.1),WeatherHash(c+7.7))*.8+.1);const float r=length(d),ring=r-t*.5;
            const float w=exp(-ring*ring*700)*(1-t)*(1-t);slope+=(r>1e-4?d/r:0)*sin(ring*70)*w;}}
    return slope*.35;
}
// ---- Surface effects (Engine/world/SurfaceEffects.h). Each renderer's constants declare: waterOptions (height, 1 = visible
// water, effects clock s, waves 0..2), waterArea (x0 z0 x1 z1), waterRipples[16] (x, z, start s, strength), stainOptions
// (count, effects clock s), stains[64] (xyz, radius m), stainColors[64] (rgb, time made s).
// Water waves (detail kind 3 on the water surface): directional swells plus fine noise, as a height in metres over xz.
float WaterHeight(float2 p,float time){
    float h=sin(dot(p,float2(.62,.78))*1.1+time*1.3)*.5+sin(dot(p,float2(-.83,.55))*1.7+time*1.7)*.3
           +sin(dot(p,float2(.2,-.98))*2.9+time*2.4)*.16+sin(dot(p,float2(-.4,-.92))*4.3+time*3.1)*.09;
    return h+(WeatherNoise(p*3.1+time*.7)-.5)*.14+(WeatherNoise(p*7.9-time*1.3)-.5)*.06;
}
// Rings from bodies crossing the surface: 1.3 m/s, 0.3 m wavelength, gone after ~4 s. Returns an xz slope.
float2 WaterRipples(float2 p,float time){
    float2 slope=0;
    [loop]for(int i=0;i<16;++i){const float4 r=waterRipples[i];const float age=time-r.z;if(age<0||age>4)continue;
        const float2 d=p-r.xy;const float distance=length(d),front=age*1.3,ring=distance-front;if(abs(ring)>1.2)continue;
        const float w=exp(-ring*ring*3)*(1-age/4)*r.w/(1+distance);slope+=(distance>1e-4?d/distance:0)*cos(ring*21)*w*.6;}
    return slope;
}
// Normal of the water surface at world xz; strength 0..1 (waves / 2); footprint = metres per pixel (fades fine detail).
float3 WaterNormal(float2 p,float strength,float footprint){
    const float time=waterOptions.z,e=.05;const float h=WaterHeight(p,time);
    float2 slope=float2(WaterHeight(p+float2(e,0),time)-h,WaterHeight(p+float2(0,e),time)-h)/e*(.16*strength)*saturate(1.4-footprint*2);
    slope+=WaterRipples(p,time);
    [branch]if(weatherFall.x>0)slope+=RainRipples(p,weatherOptions.w,weatherFall.x)*.7;
    return normalize(float3(-slope.x,1,-slope.y));
}
// Shore: surfaces under the water and a ragged band just above it are wet (inside the water area).
float WaterWetness(float3 p){
    if(waterOptions.y<.5||p.x<waterArea.x||p.x>waterArea.z||p.z<waterArea.y||p.z>waterArea.w)return 0;
    const float above=p.y-waterOptions.x;return above<=0?1:saturate(1-above/(.12+.25*WeatherNoise(p.xz*2.3+p.y)));
}
// Stains: irregular edge and a few satellite drops; wet and glossy at first, dark and matte after about a minute.
void SurfaceStains(float3 p,inout float3 color,inout float roughness,inout float metallic){
    const uint count=min(uint(stainOptions.x),64u);
    [loop]for(uint i=0;i<count;++i){const float4 s=stains[i];const float3 d=p-s.xyz;const float distance=length(d);if(distance>s.w*1.6)continue;
        const float2 q=float2(p.x+p.y*.7,p.z-p.y*.5);const float ragged=WeatherNoise(q*(4/max(s.w,.02))+i*7.3);
        float cover=smoothstep(s.w*(.9+.25*ragged),s.w*(.7+.25*ragged),distance);
        cover=max(cover,step(.8,WeatherNoise(q*(19/max(s.w,.02))+i*3.1))*smoothstep(s.w*1.6,s.w*1.1,distance));
        if(cover<=0)continue;const float4 c=stainColors[i];const float dry=smoothstep(20,90,stainOptions.y-c.w);
        const float3 stain=lerp(c.rgb*.55,c.rgb*float3(.32,.22,.2),dry);
        color=lerp(color,stain,cover*.92);roughness=lerp(roughness,lerp(.07,.55,dry),cover);metallic*=1-cover;}
}
// weather: x wetness 0..1, y snow cover 0..1, z rain (ripples) 0..1, w time (s). up: geometric normal facing the viewer.
// exposure: 1 open to the sky, 0 under a roof (rain occlusion map / RT up ray).
void WeatherSurface(float3 p,float3 up,float exposure,float4 weather,float puddleAmount,inout float3 color,inout float roughness,inout float metallic,inout float3 n){
    const float facingUp=saturate(up.y);
    const float snowNoise=WeatherNoise(p.xz*1.7)*.3+WeatherNoise(p.xz*7.3)*.15;
    const float snow=saturate(weather.y*exposure*smoothstep(.35,.75,facingUp+snowNoise-.2)*1.35);
    const float wet=saturate(max(weather.x*exposure*lerp(.55,1,facingUp),WaterWetness(p)))*(1-snow),porous=1-metallic;
    // Wet: porous materials darken (water fills the pores), every surface gets a thin glossy film.
    color*=lerp(1,.55,wet*porous);roughness=lerp(roughness,min(roughness,.14),wet);
    // Puddles: low spots of flat ground (noise), deeper with more water; a mirror with rain ripples.
    const float level=WeatherNoise(p.xz*.21)*.7+WeatherNoise(p.xz*.93)*.3;
    const float puddle=smoothstep(.62-.25*puddleAmount,.7-.25*puddleAmount,level)*smoothstep(.93,.985,facingUp)*saturate(weather.x*1.5-.35)*exposure*(1-snow)*step(.001,puddleAmount);
    color*=lerp(1,.5,puddle*porous);roughness=lerp(roughness,.02,puddle);metallic*=1-puddle;
    n=normalize(lerp(n,up,puddle));
    [branch]if(weather.z>0&&wet>0){const float2 s=RainRipples(p.xz,weather.w,weather.z)*lerp(.25*facingUp,1,puddle)*wet;n=normalize(n-float3(s.x,0,s.y));}
    // Snow: settles on faces turned up, thins out at its slope limit.
    color=lerp(color,float3(.86,.88,.92),snow);roughness=lerp(roughness,.72,snow);metallic*=1-snow;n=normalize(lerp(n,up,snow*.7));
}
// ---- Storm lightning. weatherLightning: x bolt azimuth (rad), y seed, z bolt brightness 0..1, w sky flash 0..1.
// skyLight: the weather streak light (follows the sky), so a flash stays visible by day and blinds at night.
// Flash: the clouds light up, brightest toward the strike. Used for lighting (sky misses) and seen through thinner cloud.
float3 LightningFlash(float3 d,float3 skyLight){
    const float4 l=weatherLightning;if(l.w<=0)return 0;
    const float2 h=d.xz/max(length(d.xz),1e-4),b=float2(cos(l.x),sin(l.x));const float toward=pow(saturate(dot(h,b)*.5+.5),4);
    return float3(.72,.78,1)*l.w*saturate(d.y*1.5+.35)*(.25+1.6*toward)*(dot(skyLight,1.0/3)*1.5+.4);
}
// Jagged value noise: straight segments between random points (lightning kinks instead of smooth waves).
float LightningNoise(float x,float seed){const float i=floor(x);return lerp(WeatherHash(float2(i,seed)),WeatherHash(float2(i+1,seed)),frac(x))-.5;}
// Sideways offset (rad) of a channel at height s (0 ground .. 1 cloud base).
float LightningPath(float s,float seed){float offset=0,amplitude=.07,frequency=5;
    [unroll]for(int o=0;o<5;++o){offset+=LightningNoise(s*frequency,seed+o*13.1)*amplitude;amplitude*=.5;frequency*=2.1;}return offset;}
// The bolt seen in direction d: a bright jagged core from the cloud base to the horizon with a glow and one fork.
// pixelAngle: radians per pixel (keeps the core at least ~1 pixel wide).
float3 LightningBolt(float3 d,float pixelAngle,float3 skyLight){
    const float4 l=weatherLightning;if(l.z<=0||d.y<-.01)return 0;
    const float elevation=asin(saturate(d.y)),top=.3+.15*WeatherHash(float2(l.y,3.7));if(elevation>top)return 0;
    const float s=elevation/top,around=atan2(d.z,d.x),squeeze=cos(elevation);
    float da=around-l.x-LightningPath(s,l.y);da-=6.2831853*round(da/6.2831853);da=abs(da)*squeeze;
    // fork: leaves the main channel at height f and drifts sideways on the way down
    const float f=.35+.35*WeatherHash(float2(l.y,9.1)),side=WeatherHash(float2(l.y,5.3))<.5?-1:1;float fork=1e3;
    if(s<f){float dfork=around-l.x-LightningPath(f,l.y)-side*(f-s)*.25-LightningPath(s,l.y+41)*.6;dfork-=6.2831853*round(dfork/6.2831853);fork=abs(dfork)*squeeze;}
    const float width=max(.0007,pixelAngle*.75),thin=.0007/width;
    const float core=saturate(1-da/width)*thin+saturate(1-fork/width)*thin*.45*saturate((f-s)*6);
    const float glow=exp(-da/.012)*.25+exp(-fork/.01)*.08;
    return float3(.82,.86,1)*l.z*(core*40+glow*6)*(dot(skyLight,1.0/3)*2+1)*saturate(s*12+.2);
}// Falling precipitation along one view ray. fall: x rain 0..1, y snow 0..1, z time (s). sceneDistance: distance along
// the ray to the first surface. pixelAngle: radians per pixel. Returns premultiplied colour (rgb) and coverage (a).
float4 Precipitation(float3 eye,float3 dir,float sceneDistance,float3 fall,float3 light,float pixelAngle){
    float4 result=0;const float horizontal=length(dir.xz);if(horizontal<1e-3||(fall.x<=0&&fall.y<=0))return 0;
    const float angle=atan2(dir.z,dir.x);
    [loop]for(int i=0;i<6;++i){
        const float radius=1.2*pow(1.85,float(i)),t=radius/horizontal;if(t>sceneDistance)break;
        const float height=eye.y+dir.y*t,around=angle*radius,fade=saturate(1-float(i)/6.5);float4 layer=0;
        if(WEATHER_COVERED(eye+dir*t))continue;
        [branch]if(fall.x>0){ // rain: thin bright streaks, 9 m/s, slanted by the wind
            const float v=height+fall.z*9+i*13.7,u=around+v*.12;const float2 cell=float2(.09,1.4),c=floor(float2(u,v)/cell),f=frac(float2(u,v)/cell);
            const float h=WeatherHash(c+i*7.1);
            if(h<fall.x*lerp(.25,.6,saturate(i/2.0))){const float drop=max(.0016,pixelAngle*t*.7),width=drop/cell.x,x=abs(f.x-(.2+.6*WeatherHash(c+3.3)));
                const float g=f.y-.7*WeatherHash(c+5.9),along=smoothstep(0,.03,g)*smoothstep(.26,.08,g); // a ~.3 m blurred drop
                const float a=saturate(1-x/width)*along*.2*fade*(.0016/drop);
                layer=float4(light*a,a);}}
        [branch]if(fall.y>0){ // snow: soft flakes, 1.2 m/s, drifting sideways
            const float v=height+fall.z*1.2+i*5.3;const float2 cell=float2(.32,.32),c=floor(float2(around,v)/cell);
            const float h=WeatherHash(c+i*3.7);
            if(h<fall.y*.6){const float2 centre=(c+.5+float2(.35*sin(fall.z*(.7+h)+h*40),0))*cell;const float size=max(.006,pixelAngle*t*1.2);
                const float d=length(float2(around,v)-centre)/size,a=saturate(1-d*d)*.8*fade*min(1,.006/size*2);
                layer=float4(light*a,a)*(1-layer.a)+layer;}}
        result+=layer*(1-result.a);
        if(result.a>.98)break;
    }
    return result;
}
#endif
