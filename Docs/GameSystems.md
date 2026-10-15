# 기본 게임 제작 기능 — 2026-10-08

Editor의 **File → New game systems test project...**에서 빈 폴더를 고르면 바로 실행할 수 있는 예제를 만든다. Run은 같은 뷰포트에서 실행하고 Stop/ESC는 편집 장면으로 돌아온다. 예제: WASD 이동, Space 점프, E 문 열기/닫기, F5 또는 Save checkpoint 버튼 저장. 다시 Run하면 저장한 위치를 복원한다.

이 기능은 Ruby 게임 스크립트 API다. 엔진 단독 실행과 게임 EXE에도 동작하며 Qt 에디터를 게임에 포함하지 않는다. 미리보기는 그래픽 설정만 읽고 저장·소리·게임 UI·물리·애니메이션 로직을 실행하지 않는다. 기존 렌더링 해상도 설정과 독립적으로 동작한다.

## 게임 상태와 체크포인트

```ruby
def start
  state['health'] ||= 100
  state['inventory'] ||= []
  entity.position = state['player_position'] if entity && state['player_position']
end

def update(dt)
  if input.pressed?(116) # F5
    state['player_position'] = entity.position if entity
    state['scene'] = scene.current
    state.save                 # default 슬롯
  end
end
```

`state[key]`, `state[key]=value`, `state.clear`, `state.save('slot')`, `state.load('slot')`, `state.exists?('slot')`, `state.delete('slot')`를 사용한다. 데이터는 JSON의 문자열·숫자·배열·객체·boolean·nil이며 NaN/무한대와 Ruby 객체 직렬화는 허용하지 않는다. 1 MiB, 중첩 32단계, 슬롯 이름 1~48개의 영문·숫자·하이픈·밑줄까지 지원한다.

Run 시작 때 default 슬롯을 자동으로 읽는다. 다른 슬롯은 start에서 직접 load한다. load는 파일이 없으면 false다. 저장은 임시 파일 쓰기/flush/fsync/교체로 처리하고 직전 파일은 `.bak`로 보관한다. 본 파일이 손상되면 백업을 읽으며, 둘 다 실패하면 현재 메모리 상태를 바꾸지 않고 오류를 보고한다.

저장 위치: `%LOCALAPPDATA%/Engine999/Saves/<Game.id>/`. 프로젝트 루트의 `Game.id`는 최초 실행/내보내기 때 만든다. 내보낸 게임에도 같은 식별자를 포함해 업데이트나 EXE 추출 경로 변경으로 저장 위치가 바뀌지 않는다. 프로젝트를 다른 PC로 옮길 때 Game.id도 포함한다. 새 프로젝트/Save As로 만든 별도 프로젝트는 새 식별자를 사용할 수 있다. 이미 출시한 게임의 Game.id는 변경하지 않는다.

장면 전환에서는 저장하지 않은 state 데이터도 다음 장면으로 넘긴다. Stop 후 새 Run은 디스크의 default 저장부터 시작한다. **모든 장면 객체를 자동으로 저장하지는 않는다.** 위치·인벤토리·퀘스트·열린 문·설정·진행 장면 등 복원할 데이터를 스크립트에서 넣고 적용한다. `state['scene']`를 읽어 `scene.load`할 경우 현재 장면과 비교해서 전환 루프를 피한다. 그래픽 설정도 state에 숫자/boolean으로 저장한 뒤 graphics에 적용할 수 있다.

## 소리

```ruby
def start
  @music = audio.play('Assets/Audio/music.wav', loop: true, volume: 0.3)
  @emitter = audio.play('Assets/Audio/motor.wav', loop: true,
                        position: entity.world_position, volume: 0.7)
end

def update(dt)
  audio.update(@emitter, position: entity.world_position) if entity
end
```

`audio.play`는 재생 ID를 반환한다. `volume: 0..4`, `pitch: 0.25..4`, `loop: true/false`, 선택적 `position: [x,y,z]`를 받는다. `audio.update(id, volume:, pitch:, position:)`, `audio.stop(id)`, `audio.stop_all`을 지원한다. XAudio2가 최대 64개 음원을 동시에 재생하고 종료 음원을 정리한다. Pause는 재생도 멈춘다. Stop/장면 전환은 해당 실행의 음원을 해제한다.

파일은 프로젝트 Assets 아래에 둔다.

- **`.wav`**: mono/stereo PCM 8/16/24/32 bit 또는 float32, 8~192 kHz, 파일당 64 MiB까지.
- **`.mp3` / `.m4a`(AAC) / `.wma`**: Windows Media Foundation으로 16-bit PCM으로 디코드한다. 파일 256 MiB, 디코드 결과 512 MiB, mono/stereo까지.

공간 음원은 mono이며 카메라와의 거리 감쇠와 좌우 방향을 반영한다. Assets Import에서 오디오를 고르면 `Assets/Audio`에 복사한다. OGG, 음향 차폐·반사·HRTF는 아직 없다.

## 파티클

NVIDIA PhysX 5.9 GPU PBD 파티클이다. 씬의 강체와 충돌하고, 유체는 밀도 제약으로 물처럼 퍼진다. CUDA GPU가 없으면 CPU 탄도 운동으로 대체한다(살아 있는 입자 4096개 이하에서 레이캐스트 충돌).

```ruby
def start
  physics.particle_system('water', capacity: 8000, radius: 0.04, color: [0.2, 0.4, 0.9],
    roughness: 0.05, fluid: true, lifetime: 30, viscosity: 0.01, cohesion: 0.01)
  physics.particle_system('sparks', capacity: 2000, radius: 0.01, color: [1, 0.5, 0.1],
    emissive: 40, lifetime: 0.8)
end

def update(dt)
  physics.emit_particles('sparks', position: [0, 1, 0], velocity: [0, 3, 0], count: 20, spread: 0.5)
end
```

- **시스템**: 최대 8개, 전체 65536개.
  - capacity 16..65536, radius 0.005..1 m, color 0..1, emissive 0..1000, roughness/metallic 0..1
  - lifetime 0.05..600 s, viscosity/cohesion 0..10
  - 설정을 바꾸면 그 시스템을 다시 만든다.
- **emit_particles**: count 1..65536, spread 0..100(위치 지름과 속도 흔들림). 같은 시스템의 슬롯은 링으로 재사용하므로 capacity를 넘으면 오래된 입자부터 대체한다. 큰 묶음은 겹치지 않게 생성 반경을 자동으로 넓힌다.
- **clear_particles(name)**: 시스템의 입자를 모두 지운다.
- **렌더링**: RT 전용이다.
  - 입자마다 팔면체를 그리고, 매 프레임 BLAS를 새로 빌드한다(PREFER_FAST_BUILD).
  - emissive 입자는 빛나 보이지만 광원 샘플링 목록에는 넣지 않는다. 주변을 비추려면 조명을 따로 두면 된다.
  - Raster 프로필은 파티클을 그리지 않는다.
- **아직 없는 것**: NVIDIA Flow 연기·불(볼륨 격자), 입자별 색, 스크립트에서 입자 위치 읽기.

## 게임패드

XInput 컨트롤러 0..3을 지원한다. 창에 포커스가 있을 때만 입력이 들어간다.

```ruby
def update(dt)
  pad = input.gamepad(0)
  return unless pad.connected?
  x, y = pad.left_stick          # -1..1, 데드존 제거
  jump if pad.pressed?(:a)       # 이번 틱에 눌림
  input.rumble(0, pad.right_trigger, 0)  # 저주파/고주파 모터 0..1
end
```

- **버튼**: `:a :b :x :y :start :back :left_shoulder :right_shoulder :left_thumb :right_thumb :dpad_up :dpad_down :dpad_left :dpad_right`
- **트리거**: `left_trigger` / `right_trigger` (0..1)
- **진동**: Stop이나 Run 종료 시 멈춘다. 빈 슬롯은 2초마다 다시 검사한다. 오디오 장치를 열지 못하거나 파일이 잘못되면 실행 오류 추적에 표시된다.

## 게임 UI

```ruby
def start
  ui.panel('background', rect: [10,10,330,160], color: [0.05,0.05,0.07,0.85])
  ui.label('title', 'Checkpoint', rect: [20,20,280,35])
  ui.button('save', 'Save', rect: [20,65,150,40])
  ui.progress('health', 0.8, rect: [20,120,280,20])
end

def update(dt)
  if ui.clicked?('save')
    state.save
    ui.text('title', 'Saved')
  end
end
```

UI는 1280×720 기준 좌표 `[x,y,width,height]`로 정의하고 실제 창에 맞춰 비율을 유지해 배치한다. 렌더링 해상도를 낮춰도 UI 글자는 창 해상도로 그린다. 화면 밖 숫자 범위는 ±16384, 크기는 1..16384, RGBA는 0..1이다. 엔진 viewport 위에 표시하며 TAA/블룸을 거치지 않는다.

`ui.label`, `ui.button`, `ui.panel`, `ui.progress` (값 0..1), `ui.text(id,text)`, `ui.visible(id,true/false)`, `ui.remove(id)`, `ui.clear`, `ui.clicked?(id)`를 지원한다. ID는 1~48개의 영문·숫자·밑줄·하이픈, 최대 128개 노드다. 생성 순서대로 뒤에서 앞으로 겹치며 텍스트는 최대 2048자다. 클릭은 다음 Ruby update에 전달하고 한 update 동안 유효하다. 게임 UI 변경은 편집 장면에 저장하지 않는다.

현재는 텍스트·버튼·패널·막대의 기본 HUD/알림/메뉴 구성 기능이다. 이미지, 복잡한 레이아웃·스크롤, 텍스트 입력, 게임패드 포커스 탐색, UI 시각 편집기는 아직 없다. Qt editor UI와 게임 UI는 별개다.

## 키프레임 애니메이션

```ruby
def start
  animation.clip('door_open', duration: 0.6, tracks: [
    {id: entity.id, channel: :rotation,
     keys: [[0,[0,0,0]], [0.6,[0,Math::PI/2,0]]]}
  ])
end

def update(dt)
  animation.play('door_open', loop: false, fade: 0.12) if input.pressed?(:e)
end
```

노드의 `position`, `rotation`, `scale`, `color`를 애니메이션한다. 위치/회전/크기는 부모 기준 local 값이고 회전은 라디안이다. 그룹·문·소품·카메라·광원에 적용할 수 있으며 부모 노드 애니메이션은 자식에도 전달된다. 물리 Dynamic 객체의 위치를 애니메이션으로 덮어쓰지 않는다. 물리와 함께 움직이는 장치는 Kinematic body를 사용한다.

`animation.play(name, loop: true, speed: 1, fade: 0.15)`, `animation.stop(fade: 0.15)`, `animation.pause`, `animation.resume`를 제공한다. 재생 전환은 기존 클립에서 새 클립으로 섞는다. linear 보간, Euler 축별 최단 회전 경로, looping, 속도 조절, 마지막 프레임 유지, 원래 값으로 fade-out 복귀가 있다. Play가 반환하는 player의 `time`, `playing`으로 진행 상태를 읽을 수 있다. 엔진 Pause/Step도 시간에 반영된다.

클립 최대 128개, 클립당 track 256개, track당 key 4096개, 길이 0 초과~3600초다. 같은 클립의 노드/채널 중복은 허용하지 않는다. 키는 시간이 증가해야 하고 0..duration 범위이며 값은 유한 XYZ다. scale은 0.01..10000, color는 0..1이다.

파일형 클립도 가능하다. Assets Import에서 `.e999anim` JSON을 가져와 `animation.load('Assets/Animations/Doors.e999anim')`로 정의한 후 play한다. 파일은 2 MiB까지다.

```json
{"version":1,"clips":[{"name":"open","duration":1,"tracks":[
  {"id":4,"channel":"rotation","keys":[[0,[0,0,0]],[1,[0,1.570796,0]]]}
]}]}
```

이 형식의 id는 해당 장면 노드 ID다. 프리팹을 여러 번 생성해서 ID가 바뀌는 경우 스크립트의 `animation.clip`으로 실제 ID를 넣어 정의한다. GLB 스켈레탈 클립/스킨 가져오기와 GPU 스키닝은 별도 `skeletal` API로 추가했다. Docs/SkeletalAnimation.md 참조. 루트 모션과 IK는 아직 지원하지 않는다. 타임라인 시각 편집기도 별도 작업이다.

## GPU 물리·충돌

```ruby
def start
  @controller = character(speed: 4, jump: 5,
                          radius: 0.35, height: 1.8, step: 0.3, slope: 50)
  camera.follow(entity.id, offset: [0,3,-6], target_offset: [0,0.5,0],
                collision: true, radius: 0.2)
end

def update(dt)
  @controller.update
  debug.watch('grounded', physics.grounded?(entity.id))
end
```

character는 해당 root mesh에 dynamic body (mass 80, friction/restitution 0), 수직 캡슐, 회전 잠금, WASD 이동과 지면 Space 점프를 설정한다. 중력·충돌 해결은 기존 GPU dynamics/GPU broadphase를 사용한다. renderer GPU와 같은 NVIDIA CUDA GPU가 필요하며 CPU solver fallback은 없다. 접지·계단·카메라의 scene query는 PhysX 질의 API를 사용한다.

캡슐 크기는 모델 scale과 별도로 **world 단위**다. radius 0.05..10, height ≥ radius×2..30, step 0..1, slope 1..80도. 낮은 장애물은 위쪽 여유와 도착 지면이 있을 때 올라가고, 가파른 면은 진행 방향을 제한한다. 접지는 body 중심 아래 지면과 경사로 판정한다. 발끝 일부만 걸친 복잡한 지형과 날카로운 경계는 실제 게임 맵에서 추가 조정이 필요하다. 높은 이동 속도나 매우 얇은 삼각형은 별도 테스트한다.

기존 `physics.body`, `force`, `impulse`, `velocity`, `move`, `jump`, `teleport`, `gravity=`도 유지한다. 일반 body에 `physics.capsule(entity.id, radius:, height:, step:, slope:)`를 적용할 수 있다. 기본 충돌은 cube/model bounds box 또는 sphere다.

정적 모델을 실제 삼각형 지형으로 사용하려면:

```ruby
def start
  physics.body(entity.id, type: :static)
  physics.mesh(entity.id)
end
```

삼각형 collider는 root Static model만 지원한다. 모델의 각 part transform과 object scale을 반영하고 GPU collision 데이터를 만든다. 한 collider 최대 100만 vertex / 100만 triangle이다. 최초 생성 때 cooking 비용이 있으므로 세부 모델 전체를 무조건 충돌 지형으로 쓰지 않는다. Dynamic 모델은 box/capsule/sphere proxy를 사용한다. 물리 노드는 부모 없는 root mesh여야 한다.

카메라는 target에서 원하는 eye까지 sphere sweep으로 벽 앞에 멈추며 추적 대상은 제외한다. collision:false로 끌 수 있다. 벽은 물리 body가 있어야 감지된다. radius는 0.05..2다. 일반 `camera.look_at`도 follow에서 켠 collision 설정을 적용받는다.

`on_collision(other_id)` (객체 스크립트)와 `on_collision(a,b)` (Engine.rb)는 접촉 시작 콜백이다. 캐릭터 D6 joint·GPU ragdoll은 SkeletalAnimation.md를 참조한다. trigger volume·접촉 종료는 추가 기능이다.

## 배포와 검증

게임 EXE에 Game.id, 모든 Scripts/Assets, Ruby GameServices helper를 포함한다. WAV와 animation 파일은 자동으로 포함하고 editor/Qt는 제외한다. editor ZIP에는 예제와 이 문서를 포함한다.

`GameServicesRubyTests`: 저장 백업 복구/손상 격리/슬롯 경로 검사, interpolation/pause/resume/crossfade/stop.
`GameServicesTests`: 실제 Ruby 상태 전달/UI 이벤트, native UI 버튼 클릭·삭제, XAudio2 재생/정리, GPU capsule·계단·카메라 벽 회피·정적 모델 triangle collision, 실제 Application 연결.
`StudioGameSystemsSmoke`: embedded editor 실행, UI 노드와 GPU 물리, Stop/preview 복귀 및 기존 저장·복구 흐름.

큰 맵 streaming과 독립 DXR 변경은 이번 범위에 포함하지 않았다. 기존 프로젝트 파일은 v8 호환을 유지하고 새 물리/애니메이션 설정은 Scripts에 보관한다.
