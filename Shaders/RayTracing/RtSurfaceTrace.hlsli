// Shared independent-RT surface query, including textures, alpha and cluster primitive mapping.
struct RAB_RayPayload{RAB_Surface surface;float distance;uint primitive;float2 barycentrics;};
float RAB_RayPayloadGetCommittedHitT(RAB_RayPayload p){return p.distance;}
RAB_RayPayload RAB_TraceSurfaceFrame(RayDesc ray,uint mask,bool previous){
 RAB_RayPayload result=(RAB_RayPayload)0;result.distance=RT_FAR_PLANE;
 RayQuery<RAY_FLAG_NONE> q;if(previous)q.TraceRayInline(previousScene,RAY_FLAG_NONE,mask,ray);else q.TraceRayInline(scene,RAY_FLAG_NONE,mask,ray);while(q.Proceed()){if(q.CandidateType()==CANDIDATE_NON_OPAQUE_TRIANGLE&&AcceptAlpha(q.CandidateInstanceID(),(q.CandidatePrimitiveIndex()+q.CandidateGeometryIndex()),q.CandidateTriangleBarycentrics()))q.CommitNonOpaqueTriangleHit();}
 if(q.CommittedStatus()==COMMITTED_NOTHING)return result;
        uint id=q.CommittedInstanceID(); ObjectData o=objects[id]; uint mesh=(uint)o.uvMesh.z;

        float3 p=ray.Origin+ray.Direction*q.CommittedRayT();float3 n,p0,p1,p2,geometricNormal,b=0;float2 bary,uv0,uv1,uv2,uv;bool front;uint i0=0,i1=0,i2=0;
        if((uint(o.uvMesh.w)&512)!=0){
            NativeHairSurface hair=NativeHairHit(o,mesh,q.CommittedPrimitiveIndex(),mul(q.CommittedWorldToObject3x4(),float4(p,1)),previous);
            n=hair.normal;front=dot(n,ray.Direction)<0;if(!front)n=-n;geometricNormal=n;
            p0=hair.p0;p1=hair.p1;p2=hair.p2;bary=float2(hair.parameter,0);uv0=0;uv1=float2(1,0)*o.uvMesh.xy;uv2=float2(0,1)*o.uvMesh.xy;uv=hair.uv;
        }else{
            uint triangleIndex=(q.CommittedPrimitiveIndex()+q.CommittedGeometryIndex())*3;
            i0=indices[NonUniformResourceIndex(mesh)][triangleIndex];i1=indices[NonUniformResourceIndex(mesh)][triangleIndex+1];i2=indices[NonUniformResourceIndex(mesh)][triangleIndex+2];
            bary=q.CommittedTriangleBarycentrics();b=float3(1-bary.x-bary.y,bary);
            float3 localNormal=previous?VertexPreviousNormal(mesh,i0)*b.x+VertexPreviousNormal(mesh,i1)*b.y+VertexPreviousNormal(mesh,i2)*b.z:VertexNormal(mesh,i0)*b.x+VertexNormal(mesh,i1)*b.y+VertexNormal(mesh,i2)*b.z;
            n=previous?PreviousWorldNormal(localNormal,o):normalize(mul(localNormal,(float3x3)o.normalMatrix));front=dot(n,ray.Direction)<0;if(!front)n=-n;
            uv0=VertexUv(mesh,i0)*o.uvMesh.xy;uv1=VertexUv(mesh,i1)*o.uvMesh.xy;uv2=VertexUv(mesh,i2)*o.uvMesh.xy;uv=uv0*b.x+uv1*b.y+uv2*b.z;
            float3 v0=previous?VertexPreviousPosition(mesh,i0):VertexPosition(mesh,i0),v1=previous?VertexPreviousPosition(mesh,i1):VertexPosition(mesh,i1),v2=previous?VertexPreviousPosition(mesh,i2):VertexPosition(mesh,i2);
            p0=mul(q.CommittedObjectToWorld3x4(),float4(v0,1));p1=mul(q.CommittedObjectToWorld3x4(),float4(v1,1));p2=mul(q.CommittedObjectToWorld3x4(),float4(v2,1));
            geometricNormal=normalize(cross(p1-p0,p2-p0));if(dot(geometricNormal,ray.Direction)>0)geometricNormal=-geometricNormal;
        }
        float coneWidth=q.CommittedRayT()*2/max(parameters.y,1);
        float footprint=coneWidth*max(length(uv1-uv0)/max(length(p1-p0),1e-6),length(uv2-uv0)/max(length(p2-p0),1e-6));uint flags=(uint)o.uvMesh.w;
        float3 color=o.color.rgb;float roughness=max(o.properties.x,.045),metallic=o.properties.y;
        uint seed=asuint(ray.Origin.x)^asuint(ray.Origin.y)*747796405u^asuint(ray.Direction.z)*2891336453u^(uint(parameters.z)-(previous?1:0))*277803737u;
        uv=RtParallaxUv(o,flags,uv,uv0,uv1,uv2,p0,p1,p2,n,-ray.Direction,footprint);
        float4 materialSamples[4];SampleMaterialMaps(id,flags,uv,footprint,seed,materialSamples);
        [branch]if((flags&32768)!=0)TerrainSurface(o,uv,footprint,flags,materialSamples);
        if((flags&1)!=0){color*=materialSamples[0].rgb;}
        if((flags&2)!=0){float2 d1=uv1-uv0,d2=uv2-uv0;float determinant=d1.x*d2.y-d1.y*d2.x;if(abs(determinant)>1e-8){float3 tangent=((p1-p0)*d2.y-(p2-p0)*d1.y)/determinant;if((flags&512)==0)tangent=SurfaceTangent(mesh,i0,i1,i2,b,q.CommittedObjectToWorld3x4(),tangent);tangent-=n*dot(tangent,n);if(dot(tangent,tangent)>1e-12){tangent=normalize(tangent);float3 derivativeBitangent=(-(p1-p0)*d2.x+(p2-p0)*d1.x)/determinant;float3 bitangent=normalize(cross(n,tangent))*sign(dot(cross(n,tangent),derivativeBitangent));float3 mapped=materialSamples[1].xyz*2-1;mapped.xy*=o.materialOptions.z;n=normalize(tangent*mapped.x+bitangent*mapped.y+n*mapped.z);if(dot(n,ray.Direction)>0)n=-n;}}}
        if((flags&4)!=0){roughness=max(.045,roughness*materialSamples[2].r);}
        if((flags&8)!=0){metallic=saturate(metallic*materialSamples[3].r);}
        [branch]if(skyOptions.w>0&&(flags&16384)==0)ApplyDecals(p,geometricNormal,footprint,color,roughness,metallic,n);
        float3 surfaceTangent=CharacterTangent(n,p0,p1,p2,uv0,uv1,uv2);n=LayerNormals(o,uv,footprint,n,surfaceTangent);if(dot(n,ray.Direction)>0)n=-n;{const float3 along=surfaceTangent-n*dot(surfaceTangent,n);if(dot(along,along)>1e-8)surfaceTangent=normalize(along);}

 if(lightingOptions.z>.5){uint character=(flags>>4)&15;if(character==2){roughness=lerp(roughness,.06,saturate(o.optical.z));metallic=0;}if(character==1)metallic=0;/* sheer fabric: skin (optical.zw, blue from green) shows through where the fabric faces the eye */if(character==5){float opacity=lerp(saturate(o.optical.y),1,pow(1-saturate(abs(dot(n,ray.Direction))),2.5));color=lerp(float3(o.optical.z,o.optical.w,o.optical.w*.84)*(1-.5*opacity),color,opacity);}}
 RAB_Surface s=RAB_EmptySurface();s.position=p;s.depth=length(p-(previous?previousEye.xyz:eye.xyz));s.normal=n;s.roughness=o.emissionGlass.w>.5?0:roughness;s.color=color;s.metallic=metallic;s.view=-ray.Direction;s.objectId=id+1;s.occlusionLoss=1-OcclusionAt(o,uv,footprint);s.tangent=CharacterType(o)==0?PackLobesAt(o,uv,footprint,n,surfaceTangent):surfaceTangent;s.geometry=float4(geometricNormal,front?1:-1);result.surface=s;result.distance=q.CommittedRayT();result.primitive=(q.CommittedPrimitiveIndex()+q.CommittedGeometryIndex());result.barycentrics=bary;return result;
}

RAB_RayPayload RAB_TraceSurface(RayDesc ray,uint mask){return RAB_TraceSurfaceFrame(ray,mask,false);}
RAB_RayPayload RAB_TraceNextBounce(RayDesc ray){return RAB_TraceSurface(ray,1);}

