#ifndef E999_NIGHT_STARS_HLSLI
#define E999_NIGHT_STARS_HLSLI
// Night-sky stars drawn per pixel (raster sky pass, RT camera rays). The sky textures are too coarse for
// points (one texel ~0.35 degrees), so stars live here: one candidate per small cell of the direction cube,
// placed inside its cell, drawn as a soft dot about one pixel wide. The Milky Way band stays in the sky
// texture (Atmosphere.cpp NightSky). starAngle turns the field about +Y with the time of day and the season.
uint NightStarHash(int3 c){uint h=uint(c.x)*73856093u^uint(c.y)*19349663u^uint(c.z)*83492791u;h^=h>>13;h*=0x5bd1e995u;h^=h>>15;return h;}
float NightStarUnit(uint h){return float(h&0xffffffu)/16777215.0;}
// d: unit view direction. strength: night x graphics.stars (0 = none). pixelAngle: radians per pixel.
float3 NightStars(float3 d,float starAngle,float strength,float pixelAngle){
    if(strength<=0||d.y<-.02)return 0;
    const float c=cos(starAngle),s=sin(starAngle);const float3 r=float3(d.x*c-d.z*s,d.y,d.x*s+d.z*c);
    const float K=200;const int3 cell=int3(floor(r*K));const uint h=NightStarHash(cell);
    if(NightStarUnit(h)<=.992)return 0;
    const float3 offset=float3(NightStarUnit(h*747796405u),NightStarUnit(h*2891336453u),NightStarUnit(h*1181783497u))*.5+.25;
    const float3 star=normalize((float3(cell)+offset)/K);
    const float radius=clamp(pixelAngle*1.25,2e-5,.25/K),distance=length(cross(r,star));
    float k=saturate(1-distance/radius);k*=k;if(k<=0)return 0;
    // Few bright stars, many faint ones; blue-white to orange by a second hash.
    const float bright=pow(NightStarUnit(h*2654435761u),9)*9+.3,tint=NightStarUnit(h*40503u);
    const float3 color=float3(.8+.35*tint,.95,1.2-.4*tint);
    const float horizon=saturate((d.y+.02)/.12);
    return color*(bright*k*strength*horizon);
}
#endif
