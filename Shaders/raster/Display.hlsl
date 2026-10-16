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
[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID) {
 if(any(id.xy>=uint2(dimensions.xy)))return;
 float2 uv=(float2(id.xy)+.5-fittedArea.xy)/fittedArea.zw;
 float3 color=0;
 if(all(uv>=0)&&all(uv<=1)) {
  uint2 taps=uint2(dimensions.zw/fittedArea.zw>1.5?4:1);
  for(uint y=0;y<taps.y;++y)for(uint x=0;x<taps.x;++x) {
   float2 offset=(float2(x+.5,y+.5)/float2(taps)-.5)/fittedArea.zw;
   color+=source.SampleLevel(linearClamp,uv+offset,0).rgb;
  }
  color=color/float(taps.x*taps.y);if(atlasDimensions.z<.5)color=Encode(color);
 }
 int2 overlayPixel=int2(id.xy)-int2(overlayArea.xy);
 if(all(overlayPixel>=0)&&all(overlayPixel<int2(overlayArea.zw))){float4 overlay=HdrOverlay(editorOverlay.Load(int3(overlayPixel,0)));color=overlay.rgb+color*(1-overlay.a);}
 destination[id.xy]=float4(color,1);
}

struct OverlayInput {float2 position:POSITION;float4 color:COLOR;float2 uv:TEXCOORD0;float2 edge:TEXCOORD1;};
struct OverlayOutput {float4 position:SV_POSITION;float4 color:COLOR;float2 uv:TEXCOORD0;float2 edge:TEXCOORD1;};
OverlayOutput VSOverlay(OverlayInput input){OverlayOutput output;output.position=float4(input.position/dimensions.xy*float2(2,-2)+float2(-1,1),0,1);output.color=input.color;output.uv=input.uv;output.edge=input.edge;return output;}
float4 PSOverlay(OverlayOutput input):SV_Target {float coverage=saturate(input.edge.y+.5-abs(input.edge.x));float4 color=input.color*coverage;if(input.uv.x>=0)color*=editorOverlay.SampleLevel(linearClamp,input.uv*atlasDimensions.xy,0);return HdrOverlay(color);}
