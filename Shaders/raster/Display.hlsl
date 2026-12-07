Texture2D<float4> source : register(t0);
Texture2D<float4> editorOverlay : register(t1);
RWTexture2D<float4> destination : register(u0);
SamplerState linearClamp : register(s0);
cbuffer Display : register(b0) { float4 fittedArea; float4 dimensions; float4 overlayArea; float4 atlasDimensions; }
float3 Encode(float3 c) { return lerp(12.92*c,1.055*pow(max(c,0),1/2.4)-.055,step(.0031308,c)); }
float3 Decode(float3 c) { return lerp(c/12.92,pow(max(c+.055,0)/1.055,2.4),step(.04045,c)); }
// HDR (atlasDimensions.z): scRGB output stays linear; premultiplied sRGB overlay pixels are
// linearised and scaled to paper white (atlasDimensions.w = nits / 80).
float4 HdrOverlay(float4 c){if(atlasDimensions.z<.5||c.a<=0)return c;return float4(Decode(saturate(c.rgb/c.a))*c.a*atlasDimensions.w,c.a);}
// Upscaling (render scale below 1: low hardware tiers, auto quality, resolution presets) without any vendor
// upscaler: a Catmull-Rom filter in 9 bilinear taps, clamped to the 2x2 source texels around the pixel so its
// negative lobes cannot ring, then contrast-adaptive sharpening that grows with the upscale ratio and backs off
// on edges that are already hard. Same-size and downscaled output keep the plain path.
float3 CatmullRom(float2 uv,float2 size){
 const float2 position=uv*size,center=floor(position-.5)+.5,f=position-center;
 const float2 w0=f*(-.5+f*(1-.5*f)),w1=1+f*f*(-2.5+1.5*f),w2=f*(.5+f*(2-1.5*f)),w3=f*f*(-.5+.5*f);
 const float2 w12=w1+w2,t0=(center-1)/size,t3=(center+2)/size,t12=(center+w2/w12)/size;
 float3 c=0;
 c+=source.SampleLevel(linearClamp,float2(t0.x,t0.y),0).rgb*w0.x*w0.y;
 c+=source.SampleLevel(linearClamp,float2(t12.x,t0.y),0).rgb*w12.x*w0.y;
 c+=source.SampleLevel(linearClamp,float2(t3.x,t0.y),0).rgb*w3.x*w0.y;
 c+=source.SampleLevel(linearClamp,float2(t0.x,t12.y),0).rgb*w0.x*w12.y;
 c+=source.SampleLevel(linearClamp,float2(t12.x,t12.y),0).rgb*w12.x*w12.y;
 c+=source.SampleLevel(linearClamp,float2(t3.x,t12.y),0).rgb*w3.x*w12.y;
 c+=source.SampleLevel(linearClamp,float2(t0.x,t3.y),0).rgb*w0.x*w3.y;
 c+=source.SampleLevel(linearClamp,float2(t12.x,t3.y),0).rgb*w12.x*w3.y;
 c+=source.SampleLevel(linearClamp,float2(t3.x,t3.y),0).rgb*w3.x*w3.y;
 const float weight=(w0.x+w12.x+w3.x)*(w0.y+w12.y+w3.y);
 return c/max(weight,1e-4);}
float3 Upscale(float2 uv,float ratio){
 const float2 size=dimensions.zw;const int2 base=int2(floor(uv*size-.5)),limit=int2(size)-1;
 const float3 a=source.Load(int3(clamp(base,0,limit),0)).rgb,b=source.Load(int3(clamp(base+int2(1,0),0,limit),0)).rgb;
 const float3 c=source.Load(int3(clamp(base+int2(0,1),0,limit),0)).rgb,d=source.Load(int3(clamp(base+int2(1,1),0,limit),0)).rgb;
 const float3 low=min(min(a,b),min(c,d)),high=max(max(a,b),max(c,d));
 const float3 filtered=clamp(CatmullRom(uv,size),low,high);
 // Sharpen toward the filtered value away from the local mean; soft areas get more, hard edges less (HDR has
 // no 1.0 ceiling, so only the low side limits it there).
 const float3 headroom=atlasDimensions.z<.5?min(low,1-high):low;
 const float3 amount=saturate((ratio-1)*2)*.5*sqrt(saturate(headroom/max(high,1e-4)));
 return clamp(filtered+amount*(filtered-(a+b+c+d)*.25),low,high);}
[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID) {
 if(any(id.xy>=uint2(dimensions.xy)))return;
 float2 uv=(float2(id.xy)+.5-fittedArea.xy)/fittedArea.zw;
 float3 color=0;
 if(all(uv>=0)&&all(uv<=1)) {
  const float ratio=min(fittedArea.z/dimensions.z,fittedArea.w/dimensions.w);
  if(ratio>1.01)color=Upscale(uv,ratio);
  else {
   uint2 taps=uint2(dimensions.zw/fittedArea.zw>1.5?4:1);
   for(uint y=0;y<taps.y;++y)for(uint x=0;x<taps.x;++x) {
    float2 offset=(float2(x+.5,y+.5)/float2(taps)-.5)/fittedArea.zw;
    color+=source.SampleLevel(linearClamp,uv+offset,0).rgb;
   }
   color=color/float(taps.x*taps.y);
  }
  if(atlasDimensions.z<.5)color=Encode(color);
 }
 int2 overlayPixel=int2(id.xy)-int2(overlayArea.xy);
 if(all(overlayPixel>=0)&&all(overlayPixel<int2(overlayArea.zw))){float4 overlay=HdrOverlay(editorOverlay.Load(int3(overlayPixel,0)));color=overlay.rgb+color*(1-overlay.a);}
 destination[id.xy]=float4(color,1);
}

struct OverlayInput {float2 position:POSITION;float4 color:COLOR;float2 uv:TEXCOORD0;float2 edge:TEXCOORD1;};
struct OverlayOutput {float4 position:SV_POSITION;float4 color:COLOR;float2 uv:TEXCOORD0;float2 edge:TEXCOORD1;};
OverlayOutput VSOverlay(OverlayInput input){OverlayOutput output;output.position=float4(input.position/dimensions.xy*float2(2,-2)+float2(-1,1),0,1);output.color=input.color;output.uv=input.uv;output.edge=input.edge;return output;}
float4 PSOverlay(OverlayOutput input):SV_Target {float coverage=saturate(input.edge.y+.5-abs(input.edge.x));float4 color=input.color*coverage;if(input.uv.x>=0)color*=editorOverlay.SampleLevel(linearClamp,input.uv*atlasDimensions.xy,0);return HdrOverlay(color);}
