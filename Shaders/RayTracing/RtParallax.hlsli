// C-9 height maps in RT: the same parallax occlusion mapping as the raster Cube.hlsl ParallaxUv
// (8..32 layers by view angle, white = high, depth in UV units), with the tangent frame from the
// hit triangle's positions and UVs instead of screen derivatives. Shading UV only: depth,
// silhouettes and shadows are unchanged. Flag 65536; slot textures2.w, scale terrainNormals.x.
float2 RtParallaxUv(ObjectData o,uint flags,float2 uv,float2 uv0,float2 uv1,float2 uv2,float3 p0,float3 p1,float3 p2,float3 n,float3 view,float footprint){
 [branch]if((flags&65536)==0||(flags&32768)!=0)return uv;
 const uint slot=o.textures2.w;const float scale=asfloat(o.terrainNormals.x);
 if(slot==RT_NO_TEXTURE||!(scale>0))return uv;
 const float3 e1=p1-p0,e2=p2-p0;const float2 d1=uv1-uv0,d2=uv2-uv0;const float determinant=d1.x*d2.y-d1.y*d2.x;
 if(abs(determinant)<1e-12)return uv;
 float3 t=(e1*d2.y-e2*d1.y)/determinant,b=(e2*d1.x-e1*d2.x)/determinant;
 t-=n*dot(n,t);b-=n*dot(n,b);if(dot(t,t)<1e-12||dot(b,b)<1e-12)return uv;t=normalize(t);b=normalize(b);
 const float vn=dot(view,n);if(vn<=0)return uv;
 const uint layers=(uint)lerp(32.0,8.0,vn);const float layer=1.0/layers;
 const float2 delta=float2(dot(view,t),dot(view,b))/max(vn,.2)*scale*layer;
 const float lod=TableLod(slot,footprint);
 float depth=0,surface=1-materialTextures[NonUniformResourceIndex(slot)].SampleLevel(wrapSampler,uv,lod).r;
 if(surface<=0)return uv;
 float previous=0;
 [loop]for(uint i=0;i<layers&&depth<surface;++i){previous=surface-depth;uv-=delta;depth+=layer;surface=1-materialTextures[NonUniformResourceIndex(slot)].SampleLevel(wrapSampler,uv,lod).r;}
 const float after=surface-depth;
 return uv+delta*saturate(after/min(after-previous,-1e-6));
}
