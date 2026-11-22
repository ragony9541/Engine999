# 뼈 애니메이션·GPU 스키닝

Editor의 **File → New skeletal character test project...**에서 빈 폴더를 고른다. Run: WASD 이동, Shift 달리기, Space 점프. Idle/Walk/Run/Jump 클립이 이동·접지 상태에 따라 전환된다. 1~4 키는 해당 클립을 고정해서 확인하고 0 키는 자동 전환으로 돌아온다. R은 GPU 래그돌 ON/OFF다. 눈 깜빡임·간단한 입 모양·머리카락/옷 뼈 체인·발 접지를 함께 확인한다. 캐릭터는 VRoid 모델(`Tools/VrmToGlb.py --stocking`)이고, 클립은 마네킹(`Assets/SkeletalDemo/Mannequin.glb`, 생성기 `Tools/GenerateSkeletonFixture.py`)의 것을 `Tools/RetargetGlb.py`로 옮겼다. toon 재질, 머리카락·가슴·소매 spring bone, 스타킹 천(마우스 왼쪽을 누른 채 끌기), H/J/K hit reaction, 옆의 말랑한 공(soft body)도 들어 있다(`Scripts/Player.rb`).

**애니메이션 옮기기(retarget)**: `python Tools/RetargetGlb.py 원본.glb 대상.glb 결과.glb --map mannequin-vrm --match-facing --root-offset 0 -0.78 0 --pose J_Bip_L_UpperArm z -72 --pose J_Bip_R_UpperArm z 72` 뒤 결과를 E999Converter로 변환한다. 두 rig가 비슷한 기본 자세(T-pose끼리)여야 하고, 뼈마다 기본 자세에서 바뀐 회전(world 기준)을 대상 뼈에 그대로 적용한다. `--map`은 내장 `mannequin-vrm`이나 `{"원본 뼈": "대상 뼈", "left_arm": [원본, 대상], "right_arm": [원본, 대상]}` JSON 파일이다. `--match-facing`은 대상을 원본이 보는 방향으로 돌리고, `--root-offset`은 모델 원점을 옮긴다(capsule 중심을 엉덩이에 맞출 때). `--pose 뼈 축 각도`는 모든 클립에서 그 뼈(와 아래 뼈)를 world 축으로 더 돌린다(원본 클립이 팔을 든 T-pose일 때 팔 내리기). 엉덩이 이동(translation)은 옮기지 않는다(제자리 클립).

## 모델 준비 / 가져오기

GLB 2.0에 mesh, 한 skin/rig, JOINTS_0 / WEIGHTS_0, inverse bind matrices와 클립을 함께 내보낸다. Assets Import는 E999 v4로 변환한다. 기존 E999 v1/v2/v3도 읽는다. v4 파일은 갱신한 Editor/Engine을 함께 사용한다. Inspector의 Assets 설명에 뼈 노드 수와 클립 이름이 표시된다. Place로 배치하고 객체 Ruby 스크립트를 지정한다.

지원: asset당 최대 128개 rig 노드(부모/helper 포함), 정점당 4개 bone influence, 128개 clip, clip당 384개 track, track당 10000개 key. position/rotation/scale, LINEAR/STEP, quaternion slerp를 지원한다. Quaternion 키는 정규화, scale은 양수여야 한다. 실제 deform bones 중심으로 export하고 불필요한 control/helper 노드를 정리한다. 비선형 곡선은 sampled LINEAR 키로 내보낸다.

좌표는 glTF의 오른손 좌표계를 엔진 왼손 좌표계로 변환한다. 뼈 부모와 inverse bind도 함께 변환한다. skin 이외에 뼈 노드에 붙인 rigid mesh 부분도 뼈 움직임을 따라간다. 클립 이름은 비어 있지 않고 서로 달라야 한다.

CUBICSPLINE, animation-only GLB, 여러 skin을 한 파일로 가져오기는 현재 지원하지 않는다. 기존 기본 metallic-roughness/PNG·JPEG 텍스처 제약도 유지한다.

## Ruby 재생

```ruby
def start
  skeletal.play(entity.id, 'Idle', loop: true, speed: 1, fade: 0.15)
end

def update(dt)
  if input.pressed?(:w)
    skeletal.play(entity.id, 'Walk', fade: 0.15)
  end
end
```

`skeletal.play(id, clip_name, loop: true, speed: 1, fade: 0.15)`와 `skeletal.stop(id, fade: 0.15)`를 제공한다. speed 0.01..16, fade 0..30초. 클립 이름은 가져온 모델과 정확히 일치해야 한다. 같은 clip을 다시 play하면 처음부터 재생하므로 update마다 호출하지 않고 상태가 바뀔 때 호출한다. 없는 clip/정적 모델 요청은 실행 오류로 표시한다.

playback과 fade는 엔진 simulation 시간으로 진행한다. Pause에서 멈추고 Step에서 한 프레임 진행한다. 객체마다 별도 자세·시간을 유지하므로 같은 모델 여러 개가 함께 재생 상태를 공유하지 않는다. 빠르게 전환을 반복해도 현재 섞인 자세에서 이어진다. pose fade는 smoothstep 비중으로 시작/끝의 급격한 변화도 완화한다. Stop은 bind pose로 섞어 돌아간다.

CPU는 clip sampling·뼈 계층·palette 계산을 담당하고 **정점 위치/법선 변형은 raster vertex shader에서 GPU가 처리**한다. 현재/이전 프레임 palette로 TAA 모션 벡터를 계산하며 색상·깊이·그림자 패스에 동일한 변형을 적용한다. bind bounds만으로 팔/다리가 잘려 나가지 않도록 skinned part는 기존 frustum/occlusion culling을 우회한다. 정확한 animated bounds 기반 culling은 후속 최적화다.

## 이동 / 물리

예제 Player.rb는 기존 GPU capsule controller와 카메라를 연결한다. Shift는 속도도 바꾼다. 뼈 애니메이션은 캐릭터 내부 mesh를 변형하고, root 객체의 위치는 GPU 물리가 움직인다. in-place 이동 클립을 사용한다. 수평 root motion 추출, 두 뼈 IK·발 고정·바닥 기울기·골반 보정, GPU ragdoll과 뼈 기반 hair/clothing secondary motion을 제공한다. 아래 사용법과 한계를 확인한다.

예제는 이동 방향으로 부드럽게 방향을 돌린다. 현재 캡슐 기본 중심은 객체 원점이다. 예제 rig/model은 몸 중심을 원점으로 두어 height 1.8 capsule과 맞췄다. 직접 만든 모델은 물리 원점·mesh 위치·capsule 크기를 함께 맞춘다. 정적 triangle collider로 skinned mesh를 쓰지 않고 box/sphere/capsule proxy를 사용한다.

## 렌더러 / 배포 / 확인

현재 GPU 스키닝은 raster 경로다. 독립 DXR의 animated BLAS/refit은 이번 작업에 포함하지 않으며 skinned 모델 DXR 요청은 지원되지 않는다고 보고한다. 정적 DXR 정점 stride는 새 공통 vertex 형식에 맞춰 호환 수정했다.

게임 EXE에 v4 model, Scripts와 runtime shader/helper가 포함되고 editor/Qt는 제외한다. editor ZIP에는 마네킹 예제를 포함한다.

`SkeletonTests`: GLB→E999 v4, bind pose, quaternion sampling, 다른 인스턴스 분리, pause/crossfade, Ruby 요청, GPU 화면 픽셀 변화, 그림자/실행 검증. `E999FileTests`/`E999ConverterTests`는 이전 정적 자산과 손상 파일 검사를 유지한다. `StudioSkeletalSmoke`는 editor 안의 실제 실행/Stop/preview 복귀를 검사한다.

## 캐릭터·모션 실험실

View → Character / motion laboratory를 열고 **Inspect selected character**를 누른다. 모델 객체 또는 Assets의 모델 미리보기에서 클립·뼈 계층·표정 목록을 읽는다. Play clip, Playback rate(0=정지), Seek seconds, Expression weight, 재질별 Generic/Skin/Eye/Hair를 변경할 수 있다. 실행 전에도 애니메이션과 재질을 확인하며, 게임 스크립트·물리는 실행하지 않는다. Play에서는 현재 런타임 캐릭터를 검사한다.

실험실 값은 임시다. **Copy settings as Ruby**로 코드를 복사해 객체 스크립트의 `start`에 붙이면 저장·게임 EXE에 포함된다. 새 Run은 저장된 스크립트 설정부터 시작한다. 큰 맵·독립 DXR 경로는 이 작업에서 변경하지 않는다.

## 표정 / 눈 / 입

GLB shape key POSITION/NORMAL delta와 weights animation 채널을 E999 v4에 보관한다. 현재 한 primitive당 **최대 12개 target**, weight -2..2다. target 이름은 GLB mesh extras.targetNames에서 읽는다. 없으면 Morph_0..3. 표정 수가 더 많으면 필요한 네 target을 고른 별도 얼굴 part/자산으로 준비한다. 네 개의 임의 target으로 모든 사실적 표정을 만들 수 있다는 뜻은 아니다. shape key의 mesh normals를 함께 export한다.

```ruby
def start
  skeletal.blink(entity.id, morph: 'Blink', interval: 4, duration: 0.16)
  skeletal.morph(entity.id, 'Smile', 0.25)
end

def update(dt)
  # 녹음/대사 시스템에서 계산한 입 벌림 강도를 전달한다.
  skeletal.lips(entity.id, 0.3, morph: 'MouthOpen')
end
```

blink는 부드러운 닫힘/열림과 약간 불규칙한 간격을 사용한다. lips는 shape-key 제어 API이며 음성 인식/음소 자동 생성 기능은 아니다. 애니메이션의 morph weight보다 Ruby의 명시적 morph 값이 우선한다. GPU는 현재/이전 morph weights와 현재/이전 bone palette를 사용해 색상·깊이·그림자·TAA motion을 일치시킨다.

## 두 뼈 IK / 발 접지

```ruby
skeletal.ik(entity.id, 'left_foot', root: 'Hip_L', middle: 'Knee_L',
  tip: 'Foot_L', ground: true, pole: [0,0,1], sole: 0.04, reach: 0.6)
# 손 위치: target/pole은 모델 좌표계. weight 0..1.
skeletal.ik(entity.id, 'hand', root: 'UpperArm_L', middle: 'ForeArm_L',
  tip: 'Hand_L', target: [-0.4,0.5,0.3], pole: [0,0,-1], weight: 0.8)
skeletal.remove_ik(entity.id, 'hand')
```

root → middle → tip은 직접 부모/자식이어야 한다. 두 뼈 길이를 유지하면서 가능한 범위로 target을 제한한다. ground 모드는 GPU 물리 장면의 충돌체를 아래로 조회하고 자기 캐릭터를 제외한다. 제한적 발 고정·기울기 맞춤·최대 20cm의 부드러운 골반 보정을 적용한다. 발의 로컬 Y축이 발바닥 위쪽이어야 한다. 실제 모델의 길이·축·sole·pole를 맞춰야 한다. 공중에서는 weight 0으로 전환한다. 예제는 grounded 상태로 제어한다. 현재 복잡한 장애물을 미리 피하는 보행 계획기는 없다.

## 루트 모션 / 블렌딩 / 전환 / 이벤트

```ruby
skeletal.root_motion(entity.id, 'Pelvis')
skeletal.play(entity.id, 'Walk', fade: 0.15)
# 비활성화
skeletal.root_motion(entity.id, nil)
```

수평 이동 delta를 뽑고 render pose에서 중복 이동을 제거한다. 반복 경계·여러 회 반복과 rig 부모 변환을 고려한다. 동적 character body에 기존 GPU Move 속도로 전달하므로 벽/계단 충돌을 존중한다. 회전 root motion과 jump root motion은 현재 추출하지 않는다. root motion을 쓰는 동안 일반 이동 controller가 같은 객체에 별도 Move를 보내지 않도록 한다. 추출된 이동은 다음 물리 프레임에 소비된다.

```ruby
skeletal.tree(entity.id, samples: [[0,'Idle'],[3,'Walk'],[6,'Run']], value: speed)
# 단일 clip의 상체 overlay: mask bone과 그 자손만 섞는다.
skeletal.blend(entity.id, 'Aim', 0.7, mask: 'Spine')

@motion = StudioMotionMachine.new(skeletal, entity.id,
  states: {idle: {clip: 'Idle'}, walk: {clip: 'Walk'}}, initial: :idle)
@motion.transition(:idle, :walk) { input.down?(:w) }
@motion.transition(:walk, :idle) { !input.down?(:w) }
# update에서 @motion.update

skeletal.events(entity.id, 'Walk', duration: 1,
  markers: [[0.25,'foot_left'],[0.75,'foot_right']], loop: true, speed: 1) do |name,id|
  puts name # 효과음/발자국/공격 판정 등을 호출한다.
end
```

tree는 1D 임계값 사이 두 클립을 같은 정규화 phase로 섞고 segment가 유지되는 동안 재생을 초기화하지 않는다. blend는 일반 overlay이며 additive animation은 아니다. events는 Ruby simulation 시간에서 marker를 통과할 때 호출한다. duration/speed/loop를 재생 클립과 맞춘다. 여러 loop crossing을 빠뜨리지 않으며 clip을 다른 것으로 play하면 기존 이벤트 등록을 해제한다. 같은 클립 재시작은 이벤트 시계도 초기화한다. 전환 조건은 Ruby callable로 작성하므로 입력·충돌·게임 상태를 사용할 수 있다.

## GPU secondary physics / ragdoll

```ruby
skeletal.secondary(entity.id, 'hair', bones: ['HairRoot','HairMid','HairTip'],
  stiffness: 18, damping: 6, radius: 0.035)
skeletal.secondary(entity.id, 'skirt', bones: ['SkirtRoot','SkirtMid','SkirtTip'],
  stiffness: 25, damping: 7, radius: 0.025)
skeletal.remove_secondary(entity.id, 'hair')
skeletal.ragdoll(entity.id, enabled: true, mass: 70)
skeletal.ragdoll(entity.id, enabled: false)
```

기존 PhysX **GPU dynamics / GPU broadphase** 장면에 body와 D6 joint를 만든다. CPU solver로 전환하지 않는다. secondary chain은 2..32개 직접 연결된 뼈, 객체당 최대 16개 chain이며 chain끼리 겹칠 수 없다. 첫 뼈는 애니메이션을 따라가는 kinematic anchor, 나머지는 spring/damping과 중력·충돌을 받는 GPU dynamic body다. 뼈에 스킨된 머리카락/옷이 움직인다. radius는 물리 proxy 크기다. 이동용 캡슐과의 자기 충돌을 제외하고 weighted body bones를 따라가는 kinematic box proxy와 충돌시킨다. 옷/머리카락 뼈 체인끼리의 자기 충돌은 제외한다. **천 정점 전체를 시뮬레이션하는 cloth solver, strand hair solver는 아니다.** 뼈와 weights를 가진 머리카락/스커트가 필요하다.

**Active ragdoll과 부분 ragdoll**

```ruby
skeletal.ragdoll(entity.id, drive: 0.6, follow: 0.3)              # 애니메이션을 따라가며 밀리면 휘청이고 버팀
skeletal.ragdoll(entity.id, bones: ['UpperArm_L'], drive: 0.5)     # 왼팔만 물리
skeletal.hit(entity.id, 'Head', [0, 0, 4], seconds: 0.6)           # 맞은 부위만 휘청였다가 0.6초 뒤 애니메이션으로
```

- `drive` 0..1: 관절 motor가 지금 재생 중인 애니메이션 자세로 당긴다(0 = 힘 빠진 ragdoll).
- `follow` 0..1: 각 뼈 몸체를 애니메이션 위치로 끌어당긴다. 크면 밀려도 서 있고, 작으면 쓰러진다.
- `bones:` 그 뼈와 자식 뼈만 물리로 움직이고 나머지는 계속 애니메이션한다. 캐릭터 capsule도 그대로라 걸으면서 맞은 팔만 흔들린다.
- `skeletal.hit(id, bone, impulse, limb: nil, seconds: 0.6, drive: 0.5)`: 그 부위(또는 `limb`)를 부분 ragdoll로 만들고 충격을 준 뒤 `seconds`가 지나면 끈다. 여러 부위를 연달아 때리면(머리 다음 팔) 맞은 부위가 모두 물리로 남고 각자 시간이 끝나면 하나씩 애니메이션으로 돌아간다. 부분 ragdoll 중에도 나머지 몸의 IK(`skeletal.ik`)는 그대로 적용되고, 맞은 부위의 motor도 IK 자세를 목표로 당긴다.
ragdoll은 weighted bones 주변의 box proxy와 제한된 joint를 자동 생성한다. 기본 캐릭터 body의 simulation을 끄고 뼈를 물리 결과로 변형한다. OFF에서는 body를 다시 켜고 물리 자세를 애니메이션으로 섞어 복귀한다. 120Hz 고정 물리/프레임 보간을 사용한다. 이제 안전한 바닥/겹침 검사 후 캡슐 재배치, 자동 복귀 요청과 bone별 joint limit / impulse를 제공한다. 실제 GetUp 애니메이션 클립은 모델 제작 시 준비한다. 음원 RMS 입 움직임·시간 지정 viseme와 자세한 사용법은 Docs/Gameplay.md를 참고한다. chain/ragdoll 전환·Stop·객체 삭제 시 native physics body/joint를 해제한다.

## 피부 / 눈 / 머리카락 재질

```ruby
skeletal.material(entity.id, 'Body', type: :skin, scatter: 0.35)
skeletal.material(entity.id, 'Eyes', type: :eye, wetness: 0.8)
skeletal.material(entity.id, 'Hair', type: :hair, anisotropy: 0.8)
```

name='*'이면 전체 material에 적용한다. 파라미터는 0..1. 피부는 두 거칠기 lobe 혼합·wrapped diffuse/기존 transmission 근사, 눈은 젖은 표면의 거칠기·Fresnel, hair는 UV strand 방향의 두 anisotropic highlight를 사용한다. 원거리 specular normal variance filtering을 유지한다. 색상/normal/roughness map과 정상적인 머리카락 UV가 필요하다. 피부는 현재 screen-space diffusion SSS가 아니고, 눈 profile은 실제 홍채/각막 기하와 굴절을 대신하지 않는다. hair cards는 OPAQUE/MASK를 사용하며 GLB BLEND는 지원하지 않는다.

## 애니(툰) 재질

```ruby
skeletal.material(entity.id, '*', type: :toon, outline: 0.003)                          # 전체를 셀 셰이딩 + 외곽선
skeletal.material(entity.id, 'N00_000_00_Face_00_SKIN (Instance)', type: :toon, outline: 0.003, face: true)
```

- `shade` 0..1(기본 0.55): 그늘진 쪽이 얼마나 밝게 남는지. 하늘빛은 거의 위에서 오는 평평한 빛으로 계산해 그늘이 한 톤으로 칠해진다.
- `softness` 0..1(기본 0.06): 밝은 면과 그늘의 경계 폭. 작을수록 또렷한 셀 경계.
- `rim` 0..1(기본 0.25): 가장자리 역광(림 라이트) 세기.
- `outline` 0..0.02 m(기본 0 = 없음): 뒷면을 노멀 방향으로 밀어 그리는 외곽선 두께. 거리에 따라 0.5~2배로 조절해 화면에서 비슷한 굵기를 유지한다.
- `face: true`: 얼굴 재질. 드리운 그림자를 받지 않고, 명암은 얼굴 노멀 대신 **머리 뼈(이름이 Head로 끝나는 뼈) 기준 빛 방향**으로 정한다: 정면 빛이면 전부 밝고, 옆에서 오면 그쪽 절반, 뒤에서 오면 전부 그늘이며 경계가 얼굴을 가로질러 부드럽게 움직인다(얼굴 그림자 맵의 근사. 코 모양 그림자는 아래 `face_sdf`로 직접 그린 맵을 쓴다). 재질 이름은 모델의 재질 이름 그대로다(VRoid는 `..._Face_00_SKIN (Instance)` 등).
- `face_sdf: "Assets/Textures/FaceShadow.png"`(`face: true`와 함께): 손으로 그린 얼굴 그림자 맵. 얼굴 UV 위의 흑백 값이 "빛이 정면에서 얼마나 돌아가도 그 자리가 밝게 남는지"다(0 = 정면 빛에서만 밝음, 1 = 뒤에서 와도 밝음). 코·볼 모양 그림자를 그림대로 낼 수 있다. 빛이 반대쪽에서 오면 맵을 좌우로 뒤집어 읽으니, 그림자가 반대로 나오면 이미지를 좌우 반전한다. 이 파트는 높이 맵 시차 효과를 쓰지 않는다. Raster와 RT 모두 적용된다(RT는 해와 각 광원의 방향마다 맵을 읽고, 그림자 광선도 함께 본다).
- `hair: true`: 머리카락 재질에 엔젤링(머리카락 결을 따라 띠 모양으로 반짝이는 하이라이트)을 더한다. UV가 머리카락 결 방향이어야 한다.
- **Raster와 RT 모두 지원한다.** RT에서는 경로 추적 대신 같은 셀 명암을 노이즈 없이 계산한다(해·조명마다 그림자 광선 1개, 그늘은 위에서 오는 하늘빛 한 톤, 캐릭터에서 튕기는 간접광 없음). RT 그림자 광선은 빛 쪽으로 4 cm 떨어진 곳에서 출발해 눈 위 앞머리 같은 가까운 가닥과 각진 폴리곤 경계는 그림자를 만들지 않는다(팔처럼 떨어진 부분은 만든다). RT 외곽선은 화면에서 깊이 차이로 그리며 DLSS 전에 그려 함께 다듬어진다. RT의 `face: true`는 머리 뼈 기준 명암 대신 항상 밝게 그린다.
- 외곽선은 모션 벡터에 들어가지 않는다(Raster).

## 비치는 원단 (스타킹)

```ruby
skeletal.material(entity.id, 'Stocking', type: :sheer, denier: 20, skin: [0.85, 0.62, 0.52])
```

- `denier` 5..200(기본 20): 원단 두께. 정면에서 불투명도 = 1 - e^(-denier/25)(20D ≈ 0.55, 40D ≈ 0.80, 80D ≈ 0.96). 비쳐 보이는 피부도 실에 가려 그만큼 어두워지고, 가장자리에는 실의 은은한 광택이 생긴다(Raster).
- `skin` [r, g, b] 0..1: 원단 아래 비쳐 보일 피부색. 정면(시선과 수직)일수록 피부색이 비치고, 비스듬한 가장자리일수록 실이 겹쳐 원단색이 진해진다.
- 실제 투명 처리가 아니라 색을 섞는 근사라서 불투명 패스로 그려지고 그림자·깊이도 불투명 물체와 같다. 원단 아래 실제 피부 메시가 아니라 `skin` 색이 보인다. Raster와 RT 모두 지원한다(RT는 섞은 색을 일반 표면으로 경로 추적하며, 피부색의 파랑 성분은 초록의 0.84배로 근사한다).
## 젖음과 미세 표면 (모든 재질 타입)

```ruby
skeletal.material(entity.id, 'Shirt', type: :generic, wet: 0.6, detail: :weave, detail_scale: 300, detail_strength: 0.4)
skeletal.material(entity.id, 'Body', type: :skin, detail: :pores, detail_scale: 900, detail_strength: 0.5)
```

- `wet` 0..1: 젖은 정도. 색을 최대 절반까지 어둡게 하고 거칠기를 0.08 쪽으로 낮춰 광택이 난다(가져온 원래 값 기준이라 반복해도 누적되지 않는다). Raster와 RT 모두 적용된다.
- `detail: :weave`(원단 짜임) / `:pores`(피부 모공): 텍스처 없이 셰이더에서 만드는 미세 요철 노멀. `detail_scale`은 UV 1칸당 반복 수(1..10000), `detail_strength` 0..1. 멀어져 무늬가 깨질 거리에서는 자동으로 사라진다. Raster와 RT 모두 적용된다(RT는 세기를 1/31 단위로 저장하고, toon / 유리 재질은 제외).
- `detail_map: "Assets/Textures/Skin_Detail_N.png"`: 직접 그린 반복 노멀 맵(모공·원단 결). `detail_map_scale`(UV 1칸당 반복 0.01..10000, 기본 8)·`detail_map_strength`(0..1, 기본 0.5). Raster와 RT 모두.
- `wrinkle_map: "Assets/Textures/Face_Wrinkle_N.png"`: 기본 UV의 주름 노멀 맵. 세기 = `wrinkle`(0..1, 기본 1) x `wrinkle_morph`로 고른 표정 모프의 현재 값(예: `wrinkle_morph: 'Joy'`면 웃을 때만 눈가 주름이 생김). 모프를 안 주면 `wrinkle` 그대로. Raster와 RT 모두.
- 노멀 맵 경로는 프로젝트의 `Assets/...` 경로이고 선형(Linear) 이미지로 읽는다. 클리어코트·시인·이방성 맵은 GLB 재질(KHR 확장)에서 E999Converter가 가져온다(E999Converter.md).
- 실제 정점을 밀어내는 디스플레이스먼트는 E999Converter `--displace`로 메시에 굽는다(E999Converter.md). 높이 맵 시차 효과(`Height map`)도 함께 쓸 수 있다.
고급스럽고 자연스러운 최종 화면은 사실적 모델, skin weights, 모션 캡처/손질된 클립, 표정 shape key, 눈/머리카락 mesh·texture와 조명으로 완성한다. 이 엔진 기능과 검증용 마네킹만으로 특정 상용 게임과 같은 품질을 보장하지 않는다.

검증에는 E999 v1/v2 호환, GPU morph 픽셀 변화, material profiles, IK 목표 도달, root-motion loop/multi-loop, 실제 동적 capsule과 secondary physics/발 IK의 Ruby 통합 실행, GPU ragdoll 낙하/해제, animation events/blink/tree/state machine, Qt 실험실 조작·Run/Stop을 포함한다.
