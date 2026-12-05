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
    [unroll]for(int layer=0;layer<2;++layer){
        const float2 q=p*(layer?4.1:2.7)+layer*17.3,cell=floor(q),f=frac(q);
        [unroll]for(int y=-1;y<=1;++y)[unroll]for(int x=-1;x<=1;++x){
            const float2 c=cell+float2(x,y);const float h=WeatherHash(c),cycle=time*(.9+.5*h)+h,t=frac(cycle);
            if(WeatherHash(c+floor(cycle)*1.37)>rain)continue; // this cell has a drop in this cycle
            const float2 d=f-(float2(x,y)+float2(WeatherHash(c+3.1),WeatherHash(c+7.7))*.8+.1);const float r=length(d),ring=r-t*.5;
            const float w=exp(-ring*ring*700)*(1-t)*(1-t);slope+=(r>1e-4?d/r:0)*sin(ring*70)*w;}}
    return slope*.35;
}
// weather: x wetness 0..1, y snow cover 0..1, z rain (ripples) 0..1, w time (s). up: geometric normal facing the viewer.
// exposure: 1 open to the sky, 0 under a roof (rain occlusion map / RT up ray).
void WeatherSurface(float3 p,float3 up,float exposure,float4 weather,float puddleAmount,inout float3 color,inout float roughness,inout float metallic,inout float3 n){
    const float facingUp=saturate(up.y);
    const float snowNoise=WeatherNoise(p.xz*1.7)*.3+WeatherNoise(p.xz*7.3)*.15;
    const float snow=saturate(weather.y*exposure*smoothstep(.35,.75,facingUp+snowNoise-.2)*1.35);
    const float wet=saturate(weather.x*exposure*lerp(.55,1,facingUp))*(1-snow),porous=1-metallic;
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
// Falling precipitation along one view ray. fall: x rain 0..1, y snow 0..1, z time (s). sceneDistance: distance along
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
