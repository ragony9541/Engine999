"""Generate an original rigged mannequin GLB for engine verification; no external assets."""
from pathlib import Path
import json,struct,math,sys,zlib
advanced='--advanced' in sys.argv
root=Path(__file__).resolve().parents[1]/('Assets/GameplayAdvancedDemo' if advanced else 'Assets/SkeletalDemo')
root.mkdir(parents=True,exist_ok=True)
bones=[('Pelvis',-1,[0,0,0]),('Spine',0,[0,.25,0]),('Head',1,[0,.45,0]),('Shoulder_L',1,[-.22,.12,0]),('Elbow_L',3,[-.25,0,0]),('Hand_L',4,[-.22,0,0]),('Shoulder_R',1,[.22,.12,0]),('Elbow_R',6,[.25,0,0]),('Hand_R',7,[.22,0,0]),('Hip_L',0,[-.12,-.1,0]),('Knee_L',9,[0,-.38,0]),('Hip_R',0,[.12,-.1,0]),('Knee_R',11,[0,-.38,0])]
bones.extend([('Foot_L',10,[0,-.38,0]),('Foot_R',12,[0,-.38,0]),('HairRoot',2,[0,.09,.13]),('HairMid',15,[0,-.18,.04]),('HairTip',16,[0,-.18,0]),('SkirtRoot',0,[0,-.06,.14]),('SkirtMid',18,[0,-.2,0]),('SkirtTip',19,[0,-.2,0])])
globals=[]
for name,parent,pos in bones:globals.append([pos[i]+(globals[parent][i] if parent>=0 else 0) for i in range(3)])
positions=[];normals=[];joints=[];weights=[];indices=[];uv=[]
def box(center,size,bone,child=None):
 faces=[([1,0,0],[(1,-1,-1),(1,1,-1),(1,1,1),(1,-1,1)]),([-1,0,0],[(-1,-1,1),(-1,1,1),(-1,1,-1),(-1,-1,-1)]),([0,1,0],[(-1,1,-1),(-1,1,1),(1,1,1),(1,1,-1)]),([0,-1,0],[(-1,-1,1),(-1,-1,-1),(1,-1,-1),(1,-1,1)]),([0,0,1],[(1,-1,1),(1,1,1),(-1,1,1),(-1,-1,1)]),([0,0,-1],[(-1,-1,-1),(-1,1,-1),(1,1,-1),(1,-1,-1)])]
 for normal,corners in faces:
  base=len(positions)
  for corner in corners:
   p=[center[i]+size[i]*corner[i]/2 for i in range(3)];positions.append(p);normals.append(normal);uv.append([0,0])
   mix=0.25 if child is not None and p[1]<center[1] else 0
   joints.append([bone,child or bone,0,0]);weights.append([1-mix,mix,0,0])
  indices.extend([base,base+1,base+2,base,base+2,base+3])
body_start=0
box([0,.22,0],[.38,.43,.23],1);box([0,-.04,0],[.34,.22,.22],0);box([0,.72,0],[.25,.28,.23],2)
for sign,shoulder,elbow,hand in [(-1,3,4,5),(1,6,7,8)]:
 box([sign*.35,.37,0],[.26,.11,.11],shoulder,elbow);box([sign*.58,.37,0],[.23,.09,.09],elbow);box([sign*.71,.37,0],[.11,.1,.1],hand)
for sign,hip,knee in [(-1,9,10),(1,11,12)]:
 box([sign*.12,-.28,0],[.14,.38,.16],hip,knee);box([sign*.12,-.66,0],[.11,.37,.13],knee);box([sign*.12,-.86,-.05],[.13,.09,.24],13 if sign<0 else 14)
body_end=len(indices)
eye_vertices=[]
for sign in [-1,1]:
 start=len(positions);box([sign*.065,.755,-.119],[.065,.04,.025],2);eye_vertices.extend(range(start,len(positions)))
eye_end=len(indices)
if advanced:
 # Original layered hair cards; direction follows UV.v, with shared chain weights.
 for lock in range(36):
  angle=lock*2*math.pi/36;length=(.10+.015*math.sin(lock*1.7)) if math.cos(angle)<-.4 else .38+.14*(.5+.5*math.sin(lock*1.7));width=.045+.015*(lock%3)/2;start=len(positions)
  for row in range(9):
   v=row/8;y=.86-v*length;radius=.135+.035*math.sin(v*math.pi);center=[math.sin(angle)*radius,y,math.cos(angle)*radius+.025]
   for side in [-1,1]:
    positions.append([center[0]+math.cos(angle)*width*side/2,center[1],center[2]-math.sin(angle)*width*side/2]);normals.append([math.sin(angle),.15,math.cos(angle)]);uv.append([(side+1)/2,v])
    t=max(0,min(2,(.79-y)/.18));a=int(min(1,math.floor(t)));mix=t-a;joints.append([15+a,16+a,0,0]);weights.append([1-mix,mix,0,0])
   if row:
    a=start+(row-1)*2;indices.extend([a,a+2,a+1,a+1,a+2,a+3])
else:
 for i in [15,16,17]:box([0,globals[i][1]-.06,globals[i][2]],[.18,.18,.07],i)
hair_end=len(indices)
for i in [18,19,20]:box([0,globals[i][1]-.04,globals[i][2]],[.36,.21,.045],i)
skirt_end=len(indices)
binary=bytearray();views=[];accessors=[]
def accessor(values,components,kind=5126):
 while len(binary)%4:binary.append(0)
 start=len(binary);fmt='f' if kind==5126 else 'H' if kind==5123 else 'I'
 for value in values:
  row=value if isinstance(value,list) else [value]
  binary.extend(struct.pack('<'+fmt*components,*row))
 views.append({'buffer':0,'byteOffset':start,'byteLength':len(binary)-start})
 a={'bufferView':len(views)-1,'componentType':kind,'count':len(values),'type':{1:'SCALAR',2:'VEC2',3:'VEC3',4:'VEC4',16:'MAT4'}[components]}
 if components==3 and kind==5126:a.update(min=[min(v[i] for v in values) for i in range(3)],max=[max(v[i] for v in values) for i in range(3)])
 accessors.append(a);return len(accessors)-1
attrs={'POSITION':accessor(positions,3),'NORMAL':accessor(normals,3),'JOINTS_0':accessor(joints,4,5123),'WEIGHTS_0':accessor(weights,4)};idx=accessor(indices,1,5125)
if advanced:attrs['TEXCOORD_0']=accessor(uv,2)
morphs=[]
shape_names=['Blink','Smile','MouthOpen','BrowRaise']+(['BlinkLeft','BlinkRight','MouthWide','MouthPucker','JawLeft','JawRight','Frown','CheekRaise'] if advanced else [])
for name in shape_names:
 delta=[[0.,0.,0.] for _ in positions]
 for i,p in enumerate(positions):
  if name=='Blink' and i in eye_vertices:delta[i][1]=(.755-p[1])*.95
  if name=='Smile' and joints[i][0]==2 and p[1]<.72:delta[i][1]=.025*abs(p[0])/.125
  if name=='MouthOpen' and joints[i][0]==2 and p[1]<.72:delta[i][1]=-.055
  if name=='BrowRaise' and i in eye_vertices:delta[i][1]=.025
  if name in ['BlinkLeft','BlinkRight'] and i in eye_vertices and (p[0]<0)==(name=='BlinkLeft'):delta[i][1]=(.755-p[1])*.95
  if joints[i][0]==2 and i not in eye_vertices and p[1]<.72:
   if name=='MouthWide':delta[i][0]=p[0]*.2
   if name=='MouthPucker':delta[i][0]=-p[0]*.2;delta[i][2]=-.02
   if name=='JawLeft':delta[i][0]=-.035
   if name=='JawRight':delta[i][0]=.035
   if name=='Frown':delta[i][1]=-.015
   if name=='CheekRaise':delta[i][1]=.035
 morphs.append({'POSITION':accessor(delta,3),'NORMAL':accessor([[0.,0.,0.] for _ in positions],3)})
part_indices=[accessor(indices[:body_end],1,5125),accessor(indices[body_end:eye_end],1,5125),accessor(indices[eye_end:hair_end],1,5125),accessor(indices[hair_end:skirt_end],1,5125)]
ib=[]
for p in globals:ib.append([1,0,0,0,0,1,0,0,0,0,1,0,-p[0],-p[1],-p[2],1])
ibidx=accessor(ib,16);nodes=[{'name':name,'translation':pos,'children':[]} for name,parent,pos in bones]
for i,(_,parent,_) in enumerate(bones):
 if parent>=0:nodes[parent]['children'].append(i)
nodes.append({'name':'Mannequin','mesh':0,'skin':0})
anims=[]
for name,duration,amplitude in [('Idle',2,.025),('Walk',1,.42),('Run',.65,.7),('Jump',.7,.3)]:
 samplers=[];channels=[];times=[duration*i/4 for i in range(5)];timeidx=accessor(times,1)
 for bone,phase in [(9,0),(11,math.pi),(3,math.pi),(6,0),(10,.5),(12,math.pi+.5)]:
  values=[]
  for t in times:
   angle=amplitude*math.sin(t/duration*2*math.pi+phase)
   if name=='Jump':angle=amplitude*math.sin(t/duration*math.pi)
   values.append([math.sin(angle/2),0,0,math.cos(angle/2)])
  samplers.append({'input':timeidx,'output':accessor(values,4),'interpolation':'LINEAR'});channels.append({'sampler':len(samplers)-1,'target':{'node':bone,'path':'rotation'}})
 if name=='Idle':
  values=[v for blink in [0,0,1,0,0] for v in [blink]+[0]*(len(shape_names)-1)]
  samplers.append({'input':timeidx,'output':accessor(values,1),'interpolation':'LINEAR'});channels.append({'sampler':len(samplers)-1,'target':{'node':len(nodes)-1,'path':'weights'}})
 anims.append({'name':name,'samplers':samplers,'channels':channels})
data={'asset':{'version':'2.0','generator':'Engine999 original test mannequin'},'scene':0,'scenes':[{'nodes':[0,len(nodes)-1]}],'nodes':nodes,'meshes':[{'weights':[0,0,0,0],'extras':{'targetNames':['Blink','Smile','MouthOpen','BrowRaise']},'primitives':[{'attributes':attrs,'indices':index,'material':i,'targets':morphs} for i,index in enumerate(part_indices)]}],'materials':[{'name':name,'pbrMetallicRoughness':{'baseColorFactor':color,'metallicFactor':0,'roughnessFactor':roughness}} for name,color,roughness in [('Body',[.35,.65,.9,1],.5),('Eyes',[.08,.17,.2,1],.16),('Hair',[.13,.055,.02,1],.4),('Clothing',[.1,.15,.3,1],.75)]],'skins':[{'joints':list(range(len(bones))),'skeleton':0,'inverseBindMatrices':ibidx}],'animations':anims,'buffers':[{'byteLength':len(binary)}],'bufferViews':views,'accessors':accessors}
encoded=json.dumps(data,separators=(',',':')).encode();encoded+=b' '*((-len(encoded))%4);binary+=b'\0'*((-len(binary))%4)

if advanced:
 data['meshes'][0]['weights']=[0]*len(shape_names);data['meshes'][0]['extras']['targetNames']=shape_names
 # Fine strand texture, tapered tips and irregular density; mip coverage is preserved by the importer.
 width,height=128,256;rows=bytearray()
 for y in range(height):
  rows.append(0);v=y/(height-1)
  for x in range(width):
   u=x/(width-1);strand=.5+.5*math.cos((u+.018*math.sin(v*7))*math.pi*28);edge=max(0,min(1,(.5-abs(u-.5))*18));tip=max(0,min(1,(1-v)*18));alpha=int(255*edge*tip*min(1,strand*1.8));rows.extend([235,224,196,alpha])
 def chunk(kind,value):return struct.pack('>I',len(value))+kind+value+struct.pack('>I',zlib.crc32(kind+value)&0xffffffff)
 png=b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',width,height,8,6,0,0,0))+chunk(b'IDAT',zlib.compress(rows))+chunk(b'IEND',b'')
 while len(binary)%4:binary.append(0)
 views.append({'buffer':0,'byteOffset':len(binary),'byteLength':len(png)});binary.extend(png);data['images']=[{'bufferView':len(views)-1,'mimeType':'image/png'}];data['textures']=[{'source':0}];data['materials'][2].update(alphaMode='MASK',alphaCutoff=.35,doubleSided=True);data['materials'][2]['pbrMetallicRoughness'].update(baseColorFactor=[.72,.68,.55,1],roughnessFactor=.38,baseColorTexture={'index':0});data['buffers'][0]['byteLength']=len(binary)
 encoded=json.dumps(data,separators=(',',':')).encode();encoded+=b' '*((-len(encoded))%4);binary+=b'\0'*((-len(binary))%4)
glb=struct.pack('<III',0x46546c67,2,28+len(encoded)+len(binary))+struct.pack('<II',len(encoded),0x4e4f534a)+encoded+struct.pack('<II',len(binary),0x004e4942)+binary
(root/'Mannequin.glb').write_bytes(glb)
