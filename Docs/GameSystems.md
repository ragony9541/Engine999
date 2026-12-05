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
  @music = audio.music('Assets/Audio/music.ogg', volume: 0.3, fade: 1.5) # :music 버스, 스트리밍, 교차 페이드
  @emitter = audio.play('Assets/Audio/motor.wav', loop: true,
                        position: entity.world_position, volume: 0.7)
  audio.preload('Assets/Audio/hit.wav')   # 첫 재생 지연 없이 미리 디코드
  audio.volume(:music, 0.6)               # 버스 볼륨 0..4
end

def update(dt)
  audio.update(@emitter, position: entity.world_position) if entity
end

def on_boss
  audio.music('Assets/Audio/boss.ogg', fade: 2.0)  # 이전 곡은 2초에 걸쳐 사라지고 새 곡이 들어옴
  audio.stop(@emitter, fade: 0.5)                  # 0.5초 페이드 아웃 후 정지
end
```

`audio.play(path, volume: 0..4, pitch: 0.25..4, loop:, position: [x,y,z], bus: :sfx, stream: nil, fade_in: 0..30)`은 재생 ID를 반환한다. 그 밖에 다음을 지원한다.

| API | 동작 |
|---|---|
| `audio.update(id, volume:, pitch:, position:)` | 재생 중 값 변경 |
| `audio.stop(id, fade: 0)` | 정지. `fade`초에 걸쳐 줄인 뒤 정지(그동안 `playing?`은 true) |
| `audio.stop_all` | 모두 정지 |
| `audio.fade(id, volume, seconds: 1, stop: false)` | 목표 볼륨으로 서서히 변경, `stop: true`면 끝에서 정지 |
| `audio.music(path, volume:, fade: 1, loop: true)` / `audio.stop_music(fade:)` | 배경음. :music 버스·스트리밍, 이전 곡과 교차 페이드 |
| `audio.volume(bus, 0..4)` | 버스 볼륨. 버스는 `:sfx`(기본) / `:music` / `:voice` / `:ui`. 잔향은 :sfx·:voice에만 |
| `audio.preload(path)` | 작업 스레드에서 미리 디코드해 캐시 |

**처리 방식(2026-10-20 오디오 라인)**

- **디코드:** 게임 스레드가 아닌 오디오 작업 스레드에서 한다(4 MiB 이하 WAV는 즉시). 같은 파일은 한 번만 디코드해 모든 재생이 공유하고, 캐시는 256 MiB를 넘으면 재생 중이 아닌 오래된 클립부터 비운다.
- **스트리밍:** `stream: true`, `:music` 버스, 또는 큰 파일(압축 2 MiB 초과·WAV 16 MiB 초과)은 디스크에서 0.25초 버퍼 4개로 흘려보내 메모리가 파일 길이와 무관하다. 반복 재생은 끝에서 이어 붙는다. WAV·OGG·MP3/AAC/WMA 모두 된다.
- **음원 수:** 핸들은 256개, 실제 동시 재생은 64개다. 넘으면 가장 작게 들리는 소리(배경음 제외)를 멈추고 그 ID를 종료로 알린다. 새 소리가 더 작으면 새 소리를 건너뛴다. 예외는 내지 않는다.
- **위치 음향:** X3DAudio로 출력 장치의 스피커 배치(스테레오~7.1)에 맞춰 나누고, 1 m 안쪽은 넓게 퍼지며, 음원·청자 속도로 도플러 효과가 난다. 거리 감쇠 곡선은 기존과 같다.

Pause는 재생도 멈춘다. Stop/장면 전환은 해당 실행의 음원을 해제한다.

파일은 프로젝트 Assets 아래에 둔다.

- **`.wav`**: mono/stereo PCM 8/16/24/32 bit 또는 float32, 8~192 kHz. 전체 디코드는 파일당 64 MiB까지, 스트리밍은 크기 제한이 없다.
- **`.mp3` / `.m4a`(AAC) / `.wma`**: Windows Media Foundation으로 16-bit PCM으로 디코드한다. 파일 256 MiB, 전체 디코드 결과 512 MiB(스트리밍은 제한 없음), mono/stereo까지.
- **`.ogg`(Vorbis)**: stb_vorbis 1.22로 16-bit PCM으로 디코드한다. 파일 256 MiB, 8..192 kHz다. Opus는 지원하지 않는다.

공간 음원은 mono다. Assets Import에서 오디오를 고르면 `Assets/Audio`에 복사한다. (2026-10-19) 공간 음원 사이에 물리 충돌체가 있으면 소리가 작아지고 고음이 깎인다(`audio.occlusion = false`로 끔, 청자에서 음원 0.6 m 앞까지 구 스윕, 약 0.15초에 걸쳐 변함). 청자 뒤쪽 소리는 고음이 조금 줄어든다. `audio.reverb(:room / :hall / :cave / :forest / :underwater / :off, mix: 0..1)`은 :sfx·:voice 버스 소리에 XAudio2 I3DL2 잔향을 건다. HRTF(Windows Sonic)는 아직 없다.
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
- **렌더링**: RT와 Raster 모두 입자마다 팔면체를 그린다.
  - RT는 매 프레임 BLAS를 새로 빌드한다(PREFER_FAST_BUILD). Raster는 천과 같은 정점 스트림으로 그리고 그림자도 드리운다.
  - emissive 입자는 빛나 보이지만 광원 샘플링 목록에는 넣지 않는다. 주변을 비추려면 조명을 따로 두면 된다.
- **프리셋**: `physics.particle_system('blood', preset: :blood)`. 옵션을 함께 주면 프리셋 값을 덮어쓴다.
  - `:blood`, `:paint`, `:mud`: 끈적한 유체, `stains: true`.
  - `:water`: 묽은 유체, 자국 없음.
  - `:sparks`: 빛나는 짧은 불꽃.
  - `:dust`: 가볍고 오래 떠 있는 먼지.
- **자국(stains)**: `stains: true` 시스템의 입자가 0.1초 동안 0.35 m/s보다 느리게 멈추면 그 자리 표면의 자국이 된다(입자는 사라짐).
  - 가까운 자국은 합쳐져 커진다(최대 1.5 m). 모두 64개이며, 넘으면 가장 오래된 것부터 바뀐다.
  - 처음에는 젖어 반짝이고, 20~90초에 걸쳐 어둡고 무광으로 마른다. 가장자리는 불규칙하고 작은 방울이 흩어진다.
  - `physics.clear_stains`로 모두 지운다. 두 렌더러 모두 그린다.
- **splash(name, position:, direction:, speed: 3, count: 60, spread: 0.3)**: direction 쪽 원뿔로 입자를 한 번에 뿌린다(피 튀김, 물보라).
- **아직 없는 것**: 입자별 색, 스크립트에서 입자 위치 읽기. 연기·불은 아래 "연기와 불" 참고.

## 연기와 불 (NVIDIA Flow)

NVIDIA Flow 2의 희소 격자 유체(연기·불)를 Engine999 D3D12 백엔드에서 돌린다. 백엔드 구조는 `Docs/FlowD3D12.md`에 있다. 스크립트에서 구 모양 방출기를 만들면 Run 중에 시뮬레이션한다. 결과는 Raster와 RT 화면에 합성된다.

```ruby
def start
  fluid.emitter('torch', position: [0, 0.3, 0], radius: 0.15, velocity: [0, 2, 0],
    temperature: 0.5, fuel: 0.8, smoke: 0, rate: 2)
end

def update(dt)  # 객체 스크립트: 방출기를 객체에 붙이고 Space를 누르는 동안만 켠다
  fluid.emitter('torch', position: entity.position.dup, enabled: input.down?(:space))
end
```

- **방출기**: 최대 32개. 이름은 공백·탭 없이 1..64자.
  - 같은 이름으로 다시 부르면 갱신된다.
  - position(m), velocity(±1000 m/s), radius 0.01..10 m
  - temperature, fuel, smoke 0..10, rate 0..100
  - enabled
- **값의 의미**:
  - 연료는 불이 붙을 온도 이상에서 타며 열과 연기를 만든다.
  - 열은 부력이 되어 +Y로 올라간다. 중력은 Y축 아래다.
  - rate는 방출기 안의 유체를 설정값으로 끌어당기는 세기(1/s)다. smoke가 0이면 연기는 연소에서만 생긴다.
- **fluid.remove(name)**: 방출기를 끈다. 이미 나온 연기는 남아서 흩어진다.
- **fluid.clear**: 연기·불·속도를 모두 지운다.
- **충돌**: 물리 바디(static/dynamic/kinematic)가 있는 큐브·구 객체는 연기의 장애물이다. 매 프레임 Flow 충돌 방출기로 보낸다. 안에서는 유체가 객체의 속도를 따르고 연기·열·연료를 잃는다. 최대 256개다.
- **그래픽 옵션**: Raster/RT 프로필이 따로다(`Assets/Studio/Engine.rb`).
  - `graphics.raster.fluid` / `graphics.rt.fluid` (true/false, 기본 true)
  - `graphics.raster.fluid_cell_size` / `graphics.rt.fluid_cell_size` (0.002..0.1 m, 기본 0.01): 격자 크기다. 바꾸면 기존 연기는 지워진다.
  - `graphics.raster.fluid_emission` / `graphics.rt.fluid_emission` (0..10, 기본 1): 불 밝기 배율이다. RT에서는 불빛 세기도 함께 바뀐다.
  - 끄면 시뮬레이션을 해제한다. Qt RT 설정 패널에도 같은 항목이 있다.
- **렌더링**:
  - **Raster**: Flow 레이마치가 같은 카메라와 장면 깊이로 HDR 장면 색에 합성한다. 안개 다음, TAA·블룸·톤매핑 전이고, 앞의 물체가 연기를 가린다.
  - **RT**: 경로 추적이다.
    - 매 프레임 연기·온도를 128³ 볼륨으로 옮긴다.
    - 카메라 광선이 불 발광, 연기 흡수, 조명·하늘·불로 밝혀진 연기 산란을 적분한다.
    - 모든 그림자 광선이 연기를 통과한다. 그래서 연기 그림자가 생긴다.
    - 불이 주변 표면을 비춘다(표면마다 불 구 광원 샘플 1개).
  - 색은 Flow의 불 컬러맵을 쓴다(어두운 연기 → 주황 → 밝은 노란 불꽃, HDR).
  - Flow 패스는 엔진의 프레임 커맨드 리스트 안에 기록된다.
- **한계**:
  - RT 연기 산란은 단일 산란이다. 반사된 간접광 광선은 볼륨을 적분하지 않는다.
  - 불빛은 발광 중심의 구 광원 하나로 근사한다. 기하에만 가려지고, 자기 연기에는 가려지지 않는다.
  - 충돌체는 물리 바디가 있는 큐브·구 객체뿐이다. 모델·지형은 연기를 막지 않는다.
  - 에디터 미리보기에서는 시뮬레이션하지 않는다.
- **유닛**: Flow는 센티미터 기준이라 엔진 좌표를 100배 해서 넘긴다. 셀 0.01 m = Flow 1.
- **검증**:
  - FluidSceneTests(Raster·RT, 각 90프레임):
    - 연기 기둥이 화면 픽셀의 약 4%를 바꾼다.
    - 카메라 앞 벽이 있으면 0%다.
    - fluid.clear 뒤 Raster 0%, RT 0.2%(경로 추적 노이즈).
    - RT에서 불빛이 연기 기둥 밖 바닥을 약 1.4배 밝힌다.
    - 0.8 m 높이의 보이지 않는 판 충돌체가 연기를 막는다. 판 위 연기 픽셀이 1,339개에서 0개가 된다.
    - 디버그 레이어 오류 0건.
  - GameplayRubyTests: 명령 형식, 범위 거부, 32개 제한.
  - RubyProtocolScaleTests: emitter·remove·clear가 엔진 세션에 도달한다.
  - GraphicsRubyTests: Raster/RT 프로필 분리.

## 지형

높이맵 지형이다. 텍스트 디스크립터 `.e999terrain` 하나가 높이맵, 스플랫 맵, 레이어 텍스처를 가리킨다. 엔진은 이를 청크 모델로 불러오므로 배치·선택·경계·배포는 일반 모델과 같다.

- **만들기**: 에디터 Assets 창 오른쪽 클릭 > New > `New terrain...`
  - 높이맵, 스플랫 맵, 레이어 알베도 최대 4개를 고르고 크기·높이·타일 크기를 정한다.
  - 파일을 `Assets/Terrain/<이름>/`에 복사하고 디스크립터를 써서 씬에 배치한다.
  - 디스크립터는 텍스트라 직접 고쳐도 된다.

```text
E999TERRAIN 1
heightmap height.png          # 16-bit/8-bit 회색 PNG·TIFF·BMP, 또는 정사각 16-bit LE .r16/.raw
size 512 512                  # X(폭) Z(깊이) m, 1..100000
height 60                     # 최대 높이 m, 0..10000
chunk 64                      # 청크당 쿼드 8..256
splat splat.png               # RGBA = 레이어 0..3 가중치(합으로 정규화)
layer 8 0.85 grass.png        # 타일 크기 m(0.01..10000), 거칠기(0.045..1), 알베도(sRGB)
normal 0 grass_n.png          # 레이어 0의 노멀 맵(선택)
layer 4 0.7 rock.png
```

- **EXR 높이맵**: 부동소수점 `.exr`(첫 채널)을 0..1 높이로 읽는다. 범위 밖 값은 잘리고, 정밀도는 16-bit 소스와 같다(지형 내부 0..32767 단계).
- **좌표**: 높이맵 샘플은 2..4097개/변이다. 이미지 위쪽이 +Z, 오른쪽이 +X이고, 지형 중심이 노드 원점이다. 노드의 위치·회전·스케일이 적용된다.
- **충돌**: 지형은 body 설정과 관계없이 PhysX 정적 높이필드로 충돌한다(CPU·GPU). 렌더 메시와 삼각형 분할이 같아서 레이 질의 오차는 1 mm 미만이다. Dynamic/Kinematic body를 주면 오류다.
- **RT 렌더링**: 스플랫 가중치로 레이어의 알베도·노멀·거칠기를 섞는다. 텍스처 크기와 밉 수는 객체 데이터에 함께 넣어 표면당 조회를 줄였다. 지형 레이어는 스트리밍하지 않고 바로 읽는다.
- **래스터**: 스플랫과 레이어 평균색으로 만든 매크로 컬러 맵(최대 1024²)을 그린다. 레이어 디테일은 RT에서만 보인다.
- **스크립트**: 지형 높이는 `physics.cast`로 아래 방향 레이를 쏘아 얻는다.
- **아직 없는 것**: 에디터에서 높이·스플랫 페인팅, 거리별 지형 LOD, 홀(구멍), 풀·나무 자동 배치.

## 길찾기 (내비메시)

Recast/Detour 1.6.0으로 걸을 수 있는 영역을 굽고 경로를 찾는다. 재료는 장면의 **정적 콜라이더**다. Static body, 메시 콜라이더, 지형 높이필드가 해당되고, 구·캡슐은 감싸는 상자로 본다. 그래서 충돌과 걸을 수 있는 영역이 일치한다. Dynamic/Kinematic body는 장애물로 넣지 않는다.

```ruby
def start
  nav.build(radius: 0.4, height: 1.8, climb: 0.4, slope: 45, cell: 0.2)
end
def update(dt)
  return unless nav.ready?                       # 굽기는 다음 틱 이후 끝난다
  @path ||= nav.path(entity.position.dup, [10, 0, 4])
  if @path.ready? && @path.found?
    p @path.points                                # [[x,y,z], ...] 모서리 점
  end
  nav.walk(9, [10, 0, 4], speed: 3) unless nav.walking?(9)
end
```

- **`nav.build`**: 반지름 0..10 m, 키 0.1..20 m, 오를 수 있는 턱 0..5 m, 경사 0..89°, 셀 0.05..4 m. 범위를 벗어나면 예외다.
  - 한 타일이라 셀 격자는 변마다 최대 4096개다. 넓은 맵은 `cell`을 키운다(예: 400 m는 0.1, 4 km는 1).
  - 실패하면 `nav.error`에 이유가 남고 로그에도 찍힌다. `nav.building?`이 false로 바뀌어도 `ready?`가 false면 실패한 것이다.
  - 장면이 바뀌어도 자동으로 다시 굽지 않는다. 필요할 때 다시 `nav.build`를 부른다.
- **`nav.path(from, to)`**: 결과는 다음 틱 이후 채워진다. 대기 중인 질의는 최대 128개다.
  - 양 끝은 메시 위로 맞춘다(수평 2 m, 수직 4 m 안).
  - `found?`: 끝까지 가는 경로. `partial?`: 갈 수 있는 곳 중 목표에 가장 가까운 점까지의 경로.
  - 둘 다 아니면 경로가 없다.
- **`nav.walk(id, target, speed:)`**: 동적 body가 없는 엔티티를 경로를 따라 매 틱 옮긴다. `nav.stop(id)`, `nav.walking?(id)`.
  - 캐릭터 컨트롤러를 쓰는 엔티티는 `nav.path`의 점을 목표로 직접 이동시킨다.
- **아직 없는 것**: 군중 회피(DetourCrowd), 움직이는 장애물, 오프메시 링크(점프·사다리), 타일 단위 부분 갱신, 에디터의 내비메시 표시.

## 컷신 시퀀서

한 타임라인에 카메라 샷, FOV, 노드 애니메이션 클립, 스켈레탈 클립, 소리, 자막, 페이드, 레터박스, 이벤트를 놓는다.

```ruby
def start
  sequencer.define('intro', duration: 8) do |s|
    s.camera(0..4, eye: [[0, 2, -8], [4, 3, -6]], target: [0, 1, 0], ease: :in_out)
    s.camera(4..8, path: [[4, 3, -6], [6, 2, 0], [2, 2, 6]], target: hero_id)   # Catmull-Rom 경로, 엔티티 주시
    s.fov(0..8, from: 45, to: 35)
    s.skeletal(1, hero_id, 'Wave');s.sound(1, 'Assets/Audio/wind.wav')
    s.subtitle(1..3.5, ui.tr('intro.line1'))
    s.fade(7..8, from: 0, to: 1)
    s.event(5) { gameplay.emit('intro:door') }
  end
  sequencer.play('intro') { |completed| ui.label('hint', 'Go!') }
end
```

- **카메라**:
  - `eye: [시작, 끝]`은 직선 이동이고 `path:`(2..64점)은 Catmull-Rom 곡선이다.
  - `target:`은 고정점, `[시작, 끝]`, 또는 엔티티 ID(움직이는 대상 추적)다.
  - `ease:` :linear/:in/:out/:in_out.
- **재생 중**:
  - 따라가기/궤도 카메라를 멈췄다가 끝나면 되돌린다.
  - 레터박스 막대는 0.5초 동안 나타나고 사라진다(`letterbox: false`로 끈다).
  - 자막은 화면 아래 중앙에 그린다.
- **건너뛰기**:
  - `skippable: true`(기본)면 Escape나 게임패드 Start로 끝까지 건너뛴다. 남은 이벤트는 순서대로 실행한다.
  - `sequencer.skip` / `stop` / `playing?` / `time`을 제공한다.
  - 끝 콜백은 정상 종료와 건너뛰기에서 `true`, `stop`에서 `false`를 받는다.
- **샷 옵션**: `s.camera(0..4, ..., blend: 1, fov: [50, 35], focus: [6, 2], look: :forward)`
  - `blend:` 초 동안 앞 카메라 위치에서 부드럽게 넘어온다(0 = 바로 컷).
  - `fov:` / `focus:` [시작, 끝]은 샷 동안 바뀐다. focus는 RT 피사계 심도 초점(m)이라 `graphics.rt.dof = true`가 필요하다. 시퀀스가 끝나면 그래픽 값으로 돌아간다.
  - `look: :forward`는 `path:` 레일을 따라가며 진행 방향을 본다(`target:` 없이).
- **키프레임**: `s.keys(id, [{t: 0, position: [0, 0, 0]}, {t: 2, position: [4, 0, 0], rotation: [0, 1.57, 0], ease: :in_out}])`
  - 채널은 position, rotation, scale, color(0..1), intensity(조명). 그 채널이 있는 키 사이를 보간하고, `ease:`는 뒤 키의 값이다.
  - 첫 키 전과 마지막 키 뒤에는 그 값을 유지한다. 조명 세기는 `scene.light(id, intensity:)`로 보낸다.
- **신호와 효과**:
  - `s.signal(3, 'door_open')` → 모든 스크립트의 `def on_cue(name)`이 그 시각에 불린다.
  - `s.fx(2, :explosion, position: [0, 1, 0])`, `s.shake(2, 0.3, frequency: 16, duration: 0.6)`.
- **시퀀스 파일**: 에디터 Sequencer 창이 `Assets/Cutscenes/<이름>.e999seq`(JSON)로 저장한다. `sequencer.play('<이름>')`이 처음 부를 때 읽고, `sequencer.load('Assets/Cutscenes/intro.e999seq')`로 직접 읽을 수도 있다.
  - 형식(version 1): `duration`, `skippable`, `letterbox`, `shots`(start, end, eye 또는 path, target, look, ease, blend, fov, focus), `keys`(id, keys), `clips`, `skeletal`, `sounds`(t, path, volume), `subtitles`(start, end, text), `fades`, `signals`(t, name), `fx`(t, effect, position, direction, scale), `shakes`(t, amplitude, frequency, duration).
- **카메라 직접**: `camera.focus = 3.5`(0 = 그래픽 값), `camera.shake(0.2, frequency: 18, duration: 0.5)`(스크립트 카메라에만, 끝날수록 약해짐).

### 에디터 Sequencer 창

- **열기**: Assets 창 오른쪽 클릭 > New > New cutscene... 가 `Assets/Cutscenes/<이름>.e999seq`를 만들고 창을 연다. 있는 파일은 더블클릭한다.
- **타임라인**:
  - 줄은 Camera(샷), 키를 단 물체마다 한 줄, Clips, Skeletal, Sounds, Subtitles, Fades, Signals, Effects, Shakes 순이다.
  - 위 눈금을 클릭하거나 끌면 시각이 움직인다. viewport 카메라와 키를 단 물체가 그 시각 모습으로 따라간다.
  - 막대(구간)와 마름모(시점)를 끌면 0.05초 단위로 옮겨진다. Play는 창 안에서 재생한다.
- **Add 메뉴**(현재 시각에 놓는다):
  - Camera shot from view / Camera rail from view: 지금 viewport 시점으로 샷이나 레일을 만든다.
  - Key selected object here: 선택한 물체의 위치·회전·크기를 키로 넣는다.
  - Signal, Effect, Camera shake, Sound, Subtitle, Fade, Node clip, Skeletal clip.
- **오른쪽 패널**: 고른 항목의 값을 고친다. 샷에는 Start/End eye = current view, 레일에는 Add rail point = current view, Look at selected object 버튼이 있다.
- **Run in game**: 저장한 뒤 게임을 Run 하고 이 시퀀스를 바로 재생한다.
- 창을 닫거나 Run / 저장하면 미리보기로 옮긴 물체는 원래 자리로 돌아간다.


## 시각 효과 (fx)

한 번 부르면 파티클, 사라지는 섬광 조명, 카메라 흔들림, 소리가 함께 나온다.

```ruby
fx.play(:explosion, position: [0, 1, 0])
fx.play(:blood_hit, position: hit, direction: normal, scale: 0.5)
fx.play('Assets/FX/Boom.e999fx', position: p)
scene.flash([0, 2, 0], color: [1, 0.6, 0.3], intensity: 300, range: 10, duration: 0.3)
```

- **프리셋**: `:explosion`, `:blood_hit`(바닥에 자국), `:magic`, `:sparks`, `:splash`. `fx.presets`가 목록이다.
- **효과 파일** `.e999fx`(JSON, 에디터 VFX 창이 `Assets/FX`에 저장):
  - `particles`: 최대 8개. `preset`(blood, paint, mud, water, sparks, dust) 또는 `system`(particle_system 설정)에 `count` 1..4096, `speed`, `spread`, `delay` 초, `offset`.
  - `flash`: color, intensity 0..100000, range m, duration 초. `shake`: amplitude 0..2 m, frequency, duration. `sound`: path, volume.
- **scale**: 개수·범위·섬광·흔들림을 함께 키운다(0.05..20). `direction`은 파티클이 튀는 방향이다.
- 파티클 시스템은 프리셋/설정마다 한 번만 만든다(`fx_<preset>`). 스크립트의 시스템과 합쳐 8개 제한을 지킨다.
- 섬광 조명은 64개까지, 그림자는 없다. 두 렌더러 모두 비춘다.
- `fire`: NVIDIA Flow 불꽃 한 번(radius, duration, temperature, fuel, smoke, rate, velocity). 그래픽 fluid가 켜져 있어야 한다.
- **데칼**: blood, paint, mud 파티클은 떨어진 곳에 자국을 남긴다.

### 에디터 Effect 창

- **열기**: Assets 창 오른쪽 클릭 > New > New effect... 가 `Assets/FX/<이름>.e999fx`(explosion 값으로 시작)를 만들고 창을 연다. 있는 파일은 더블클릭한다.
- **왼쪽 목록**: General, Particles 1..8, Flash light, Camera shake, Fire burst, Sound. Add로 넣고 Remove로 뺀다.
- **Preset**: 고른 프리셋 값으로 효과 전체를 바꾼다(저장 전까지 파일은 그대로).
- **Particles**: 프리셋(blood, paint, mud, water, sparks, dust) 또는 custom(색, 크기, 발광, 수명, 유체, 자국)을 고른다.
- **Preview in game**: 저장한 뒤 게임을 Run 하고, 카메라 5 m 앞에서 효과를 (길이 + 1초)마다 되풀이한다.


## 네트워킹

UDP 기반이다. 호스트 하나에 클라이언트 최대 32개가 붙는 별 구조이고, 클라이언트끼리 보낼 메시지는 호스트 스크립트가 중계한다.

```ruby
def start
  net.host(7777, max_peers: 8)              # 서버. bind: '127.0.0.1'로 로컬만 받을 수도 있다
  # net.connect('192.168.0.10', 7777)       # 클라이언트(이름 또는 IPv4)
end

def update(dt)
  net.poll.each do |kind, peer, data|        # :connected / :disconnected / :message / :error
    net.broadcast("#{peer}: #{data}") if kind == :message && net.host?
  end
  net.send_message(0, 'move 1 2', reliable: false) if net.connected? && !net.host?
end
```

- **식별**: 호스트는 peer 0이고, 클라이언트는 접속 순서대로 1, 2, ...를 받는다. `net.id`, `net.peers`, `net.port`, `net.host?`, `net.connected?`로 상태를 읽는다.
- **신뢰 메시지**(`reliable: true`, 기본): 확인 응답이 올 때까지 다시 보내고 보낸 순서대로 전달한다.
- **비신뢰 메시지**: 도착하는 대로 전달한다. 위치 동기화처럼 최신 값만 중요할 때 쓴다.
- **메시지**: 1200바이트 이하 문자열이다(바이너리 가능).
- **연결 유지·종료**: 0.5초마다 생존 신호를 보내고, 5초 동안 소식이 없으면 끊긴 것으로 본다. `net.close`는 상대에게 종료를 알린다. Stop을 누르면 자동으로 닫힌다.
- **오류 처리**: 포트 사용 중, 이름 해석 실패 같은 소켓 오류는 `:error` 이벤트로 받는다. 잘못된 인수는 스크립트 오류다.
- **방화벽**: 다른 PC에서 접속하려면 Windows 방화벽에서 해당 포트를 허용해야 한다(처음 호스트할 때 Windows가 물어볼 수 있다).
- **아직 없는 것**: 암호화·인증, NAT 통과(릴레이/홀펀칭), 엔티티 자동 복제(상태 동기화는 스크립트가 메시지로 한다), IPv6.

## 게임 UI와 현지화

UI는 GPU로 그린다. Direct2D/DirectWrite가 D3D11On12로 같은 큐에서 UI 레이어를 그리고(내용이 바뀔 때만), 프레임 끝에 백 버퍼 위에 합성한다. 좌표는 1280×720 가상 화면을 창에 맞춰 레터박스한 값이다. 이전의 Win32 자식 창 UI는 없앴다.

```ruby
def start
  ui.load_font('Assets/Fonts/NotoSansKR-Regular.ttf')           # TTF/OTF/TTC, 최대 16개
  ui.locale = 'ko'                                               # Assets/Locale/ko.txt
  ui.panel('hud', rect: [10, 10, 330, 160], color: [0.05, 0.05, 0.07, 0.85])
  ui.label('title', ui.tr('hud.title', name: 'Ari'), rect: [20, 20, 300, 40],
    color: [0, 0, 0, 0], text_color: [1, 0.9, 0.6, 1], size: 28, align: :center, font: 'Noto Sans KR')
  ui.button('save', ui.tr('menu.save'), rect: [20, 70, 150, 40])
  ui.image('logo', 'Assets/UI/logo.png', rect: [1100, 20, 160, 80], opacity: 0.9)
end
```

- **텍스트 옵션**: `text_color` RGBA 0..1, `size` 0(높이의 45%) 또는 6..200, `align` :left/:center/:right, `font`(시스템 글꼴 또는 load_font로 읽은 글꼴의 패밀리 이름).
  - 한글처럼 글꼴에 없는 글자는 시스템 글꼴로 자동 대체된다. 줄바꿈(`\n`)이 있으면 여러 줄로 그리고, 넘치면 말줄임표로 줄인다.
- **배경과 투명도**: `color`의 알파는 배경에만 적용된다(글자는 `text_color` 알파). 버튼은 모서리가 둥글다.
- **이미지**: `ui.image`는 Assets의 PNG/JPG/BMP를 그린다.
- **클릭**:
  - 보이는 UI 위의 마우스 왼쪽 클릭은 게임 입력으로 가지 않는다.
  - 맨 위 노드가 버튼이면 `ui.clicked?(id)`가 참이 된다(누를 때 판정).
- **현지화 파일**: `ui.locale = 'ko'`는 `Assets/Locale/ko.txt`를 읽는다.
  - 형식은 UTF-8 `키 = 문장` 줄이고 `#`은 주석, `\n`은 줄바꿈이다.
  - `ui.tr('키', 이름: 값)`은 `{이름}`을 바꿔 넣는다. 키가 없으면 키를 그대로 돌려준다.
- **프레임 생성(DLSS-G)**: UI가 있으면 UI를 합성하기 전 이미지를 HUD-less 색으로, UI 레이어를 UI 색·알파로 넘긴다. 그래서 UI는 보간하지 않는다.
- **입력 칸 (2026-10-19)**: `ui.text_input('name', rect:, placeholder: '이름', max: 16)`은 칸을 그리고 현재 글자를 돌려준다.
  - 클릭하면 포커스를 얻는다. 입력은 엔진 창의 `WM_CHAR`이므로 IME로 확정한 한글도 들어간다. (2026-10-20) 조합 중인 글자(아직 확정되지 않은 한글 음절)는 Windows 조합 창 대신 칸 안의 커서 위치에 바로 그려진다(`input.composition`으로도 읽을 수 있음).
  - ←/→/Home/End로 커서를 옮기고, 글자는 커서 위치에 들어간다. Backspace는 커서 앞, Delete는 커서 뒤 글자를 지운다. Enter는 제출한다(그 update 동안 `ui.submitted?('name')`). Escape나 다른 곳 클릭은 포커스를 놓는다. `ui.input_cursor('name')`은 커서 위치(글자 수)다.
  - 포커스가 있는 동안 `ui.typing?`이 참이고, 스크립트의 키보드 입력(`input.down?`/`pressed?`, 기본 캐릭터 WASD·점프)은 눌리지 않은 것으로 읽힌다. 마우스는 그대로다.
  - `ui.input_value(id)`, `ui.set_input(id, text)`, `ui.focus(id)` / `ui.focus(nil)`.
- **스크롤 목록**: `ui.scroll_list('inv', items, rect:, item_height: 36, spacing: 4)`는 들어가는 줄만 버튼 `inv-<번호>`로 그리고 스크롤 막대를 붙인다.
  - 목록 위에서 마우스 휠을 굴리거나 `ui.scroll('inv', 줄 수)`(게임패드 등)로 움직인다. `ui.selected('inv')`는 이번 update에 누른 항목 번호(없으면 nil)다.
  - 보이는 줄만 노드로 만들므로 항목 수가 많아도 128개 제한에 걸리지 않는다(보이는 줄 + 2개).
- **자동 배치**: `ui.stack(x:, y:, width:, height: 40, spacing: 8, direction: :vertical) { |s| s.label(...); s.button(...); s.space(10) }`는 `rect:` 없이 차례로 놓는다(각 자식 `height:`/`width:` 지정 가능, `:horizontal`도 있음). `ui.grid(x:, y:, width:, columns: 3)`는 같은 크기 칸을 줄마다 채운다. `place`로 다음 rect만 받을 수도 있다.
- **게임패드 탐색**: `ui.gamepad_navigation = true`면 패드 0의 D-pad가 보이는 버튼·입력 칸 사이에서 강조를 그 방향의 가장 가까운 노드로 옮기고, A가 누른다(입력 칸은 포커스, B로 놓음). 강조된 노드는 밝게 그린다. `ui.highlighted`가 현재 ID다. 마우스 클릭도 그대로 동작한다.
- `input.wheel`(휠 단계), `input.cursor`(1280×720 UI 좌표, 창 밖이면 nil), `input.text`(이번 update에 친 글자)도 스크립트에서 읽을 수 있다.
- **검증**: GameUiRubyTests(포커스·한글·Backspace·최대 길이·Enter·키보드 차단·휠·끝 고정·선택·stack/grid), GameUiTests(input 클릭 판정, 캔버스 좌표).
- **아직 없는 것**: IME 조합 중 글자 표시, 입력 칸 안 커서 이동·선택, 게임패드용 화면 키보드, HDR 출력용 UI 밝기 조절(HDR10 단계에서 처리).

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

UI는 1280×720 기준 좌표 `[x,y,width,height]`로 정의하고 실제 창에 맞춰 비율을 유지해 배치한다. 렌더링 해상도를 낮춰도 UI 글자는 창 해상도로 그린다. 화면 밖 숫자 범위는 ±16384, 크기는 1..16384, RGBA는 0..1이다. 톤매핑·업스케일 뒤 백 버퍼에 합성하므로 TAA/블룸/DLSS를 거치지 않는다.

`ui.label`, `ui.button`, `ui.panel`, `ui.progress` (값 0..1), `ui.text(id,text)`, `ui.visible(id,true/false)`, `ui.remove(id)`, `ui.clear`, `ui.clicked?(id)`를 지원한다. ID는 1~48개의 영문·숫자·밑줄·하이픈, 최대 128개 노드다. 생성 순서대로 뒤에서 앞으로 겹치며 텍스트는 최대 2048자다. 클릭은 다음 Ruby update에 전달하고 한 update 동안 유효하다. 게임 UI 변경은 편집 장면에 저장하지 않는다.

2026-10-16부터 GPU로 그리며 글자색·크기·정렬·글꼴, 이미지, 현지화가 추가됐다(아래 "게임 UI와 현지화"). 2026-10-19에 입력 칸·스크롤 목록·자동 배치(stack/grid)가 추가됐다. 게임패드 탐색도 있다. UI 시각 편집기는 아직 없다. Qt editor UI와 게임 UI는 별개다.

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

예제: New project…에서 **Physics showcase** 템플릿을 고르거나(설치 폴더의 `Assets/PhysicsShowcase/PhysicsShowcase.e999project`는 읽기 전용이라 템플릿으로 복사해 쓰는 것을 권장) Run하면 기둥에 매달린 밧줄, 말랑한 공, 떨어진 쇠공에 실행 중 조각나는 상자, 바람에 날리는 깃발, 엔진·변속기 자동차·탱크·오토바이가 한 장면에서 움직인다(스크립트는 `Scripts/Engine.rb`).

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

character는 해당 root mesh에 dynamic body (mass 80, friction/restitution 0), 수직 캡슐, 회전 잠금, WASD 이동과 지면 Space 점프를 설정한다. 중력·충돌 해결은 기존 GPU dynamics/GPU broadphase를 사용한다. renderer GPU가 CUDA를 지원하는 NVIDIA GPU면 GPU로, 아니면(AMD·Intel, CUDA 초기화 실패) 자동으로 CPU dynamics/ABP broadphase로 실행한다(`PhysicsWorld::Backend::Automatic`, CpuPhysicsFallbackTests). 접지·계단·카메라의 scene query는 PhysX 질의 API를 사용한다.

캡슐 크기는 모델 scale과 별도로 **world 단위**다. radius 0.05..10, height ≥ radius×2..30, step 0..1, slope 1..80도. 낮은 장애물은 위쪽 여유와 도착 지면이 있을 때 올라가고, 가파른 면은 진행 방향을 제한한다. 접지는 body 중심 아래 지면과 경사로 판정한다. 발끝 일부만 걸친 복잡한 지형과 날카로운 경계는 실제 게임 맵에서 추가 조정이 필요하다. 높은 이동 속도나 매우 얇은 삼각형은 별도 테스트한다.

기존 `physics.body`, `force`, `impulse`, `velocity`, `move`, `jump`, `teleport`, `gravity=`도 유지한다. 일반 body에 `physics.capsule(entity.id, radius:, height:, step:, slope:)`를 적용할 수 있다. 기본 충돌은 cube/model bounds box 또는 sphere다.

정적 모델을 실제 삼각형 지형으로 사용하려면:

```ruby
def start
  physics.body(entity.id, type: :static)
  physics.mesh(entity.id)
end
```

삼각형 collider는 Static model만 지원한다. 모델의 각 part transform과 object scale을 반영하고 GPU collision 데이터를 만든다. 한 collider 최대 100만 vertex / 100만 triangle이다. 최초 생성 때 cooking 비용이 있으므로 세부 모델 전체를 무조건 충돌 지형으로 쓰지 않는다. 움직이는 모델은 box/capsule/sphere 또는 아래의 볼록 껍질(convex)을 쓴다.

### 몸체 옵션 (트리거·레이어·볼록 껍질·잠금·감쇠)

`physics.body`에 옵션을 함께 주거나 한 가지씩 바꾸는 함수를 쓴다. 옵션이 바뀌면 그 몸체의 충돌체를 다시 만든다.

```ruby
physics.body(id, type: :dynamic, layer: 2, shape: :convex, damping: 0.1, angular_damping: 0.05,
             lock_position: [false, false, false], lock_rotation: [true, false, true], ccd: true, sleep: true)
physics.body(zone_id, type: :static, trigger: true)   # 통과하는 영역: on_trigger_enter / exit만 알림
physics.layer(id, 3)                 # 레이어 0..31 (기본 0). physics.layer(id)는 현재 값
physics.trigger(id)                  # trigger: true
physics.convex(id)                   # 모델의 볼록 껍질로 충돌 (shape: :convex)
physics.damping(id, linear: 0.5, angular: 1)
physics.lock(id, position: [false, true, false], rotation: [true, true, true])
physics.collide_layers(1, 2, false)  # 레이어 1과 2는 서로 통과 (기본은 모든 쌍이 충돌)
physics.time_scale = 0.2             # 물리 시간 배속 0..4 (0 정지, 0.2 슬로모션)
```

| 옵션 | 값 | 설명 |
|---|---|---|
| `layer` | 0..31 | `collide_layers`로 충돌 여부를 정하는 레이어. `physics.cast` / `overlap`의 `layers:`로 질의에서 거를 수 있다 |
| `trigger` | true / false | 충돌하지 않고 들어옴·나감만 알린다. 레이·스윕·overlap과 접지 검사에는 보이지 않는다. 상자·구·캡슐·볼록 껍질만 가능(삼각형 메시·지형은 불가) |
| `shape` | `:auto` / `:convex` | `:auto`는 큐브·모델 경계 상자 또는 구. `:convex`는 모델 정점의 볼록 껍질(정점 최대 64개, GPU 동역학 조건). 모델이 아니면 오류 |
| `damping` / `angular_damping` | 0..1000 | 이동·회전 감쇠(공기 저항). 기본 0 / 0.05 |
| `lock_position` / `lock_rotation` | [x, y, z] true/false | 축 고정. 2D 게임처럼 Z 이동을 막거나 넘어지지 않는 물체를 만든다 |
| `ccd` | true / false | 빠른 물체가 얇은 벽을 뚫지 않는 연속 충돌 검사. 기본 true |
| `sleep` | true / false | false면 멈춰도 잠들지 않는다(계속 깨어 있어야 하는 물체) |

### 충돌·트리거 콜백과 overlap

```ruby
# 객체 스크립트
def on_collision(other_id, contact)   # contact를 받으면 접촉 정보가 온다 (on_collision(other_id)도 그대로 동작)
  audio.play('Assets/Audio/hit.wav', volume: [contact.impulse / 10.0, 1].min) if contact.impulse > 2
end
def on_collision_end(other_id); end    # 떨어질 때
def on_trigger_enter(other_id); end    # 트리거에 들어옴 (트리거 자신의 스크립트에는 들어온 물체, 들어온 물체의 스크립트에는 트리거)
def on_trigger_exit(other_id); end

# Engine.rb: on_collision(a, b), on_collision_end(a, b), on_trigger_enter(trigger, other), on_trigger_exit(trigger, other)

def update(dt)
  @near ||= physics.overlap(entity.world_position, 3, layers: [2], ignore: entity.id)   # 반지름 3 m 안의 몸체
  if @near.ready?
    @near.ids.each { |id| gameplay.attack(id, damage: 10) }
    @near = nil
  end
end
```

- `contact.point`: 첫 접촉점(월드 좌표). `contact.normal`: 상대에서 이 물체 쪽을 향하는 법선. `contact.impulse`: 부딪힌 세기(N·s). 소리 크기나 낙하 피해에 쓴다.
- 캐릭터 래그돌의 뼈 몸체는 캐릭터 id를 공유하므로 트리거에는 캐릭터당 한 번만 들어오고 나간다.
- `physics.overlap(center, radius, layers:, ignore:)`은 다음 프레임에 `ready?`가 되고 `ids`(각 id 한 번, 트리거 제외)를 돌려준다. 대기 중 최대 128개.
- 모양 지정: `physics.overlap(center, shape: :box, size: [2, 1, 4], rotation: [0, 45, 0])`, `physics.overlap(center, 0.3, shape: :capsule, height: 1.8)`. `physics.cast(origin, direction, shape: :box, size: [...])` / `shape: :capsule, radius:, height:`는 그 모양을 쓸고 지나가며(sweep) 처음 닿는 곳을 돌려준다. `size`는 상자 전체 크기(m), capsule `height`는 끝에서 끝까지, `rotation`은 도(degree). 모양을 주지 않으면 지금처럼 구(`radius`)나 ray다.
- 트리거에 들어온 물체가 삭제되면 나감 알림 없이 사라진다.

카메라는 target에서 원하는 eye까지 sphere sweep으로 벽 앞에 멈추며 추적 대상은 제외한다. collision:false로 끌 수 있다. 벽은 물리 body가 있어야 감지된다. radius는 0.05..2다. 일반 `camera.look_at`도 follow에서 켠 collision 설정을 적용받는다.

### 웅크리기 (crouch)

```ruby
@player = character(speed: 4, jump: 5)
def update(dt)
  @player.crouch(input.down?(:c))   # 누르는 동안 1.0 m capsule, 속도 절반
  @player.update(dt)
end
```

- `crouch(true, height: 1.0, speed: 0.5)`: capsule을 그 높이로 줄인다. 발은 그 자리에 있고 속도는 유지한다.
- `crouch(false)`: 머리 위에 물체가 없을 때만 일어선다(겹침 검사가 끝날 때까지 웅크린 채). `crouched?`로 상태를 본다.
### 폭발·물·바람·움직이는 발판

```ruby
physics.explode([0, 0.5, 3], radius: 6, impulse: 80, up: 0.4)   # 범위 안 동적 몸체를 바깥·위로 날림
physics.water(height: 0.8, density: 1000, drag: 1.5)             # 높이 0.8 m 아래는 물: 가벼운 물체는 뜨고 무거운 물체는 가라앉음
physics.water(height: 0.8, visible: true, area: [-10, -10, 10, 10], waves: 0.5)  # 보이는 수면 (x0, z0, x1, z1)
physics.water(enabled: false)
physics.wind = [4, 0, 1]                                          # 천이 바람에 날림 (m/s)
```

- 폭발: 몸체 경계 중심이 반지름 안에 있으면 중심에서 멀어지는 충격(N·s)을 준다. 가장자리로 갈수록 0까지 줄고, `up` 비율만큼 위로도 민다. 래그돌 뼈도 날아간다.
- 물: 수면 아래로 잠긴 비율 × 경계 상자 부피 × 밀도만큼 떠오르고, 잠긴 만큼 `drag`(1/초)로 속도를 잃는다. 경계 상자로 계산하므로 구는 실제보다 조금 더 잘 뜬다.
  - `area:`를 주면 그 xz 사각형 안에서만 물이다(기본: 어디나).
  - `visible: true`면 수면을 그린다(두 렌더러). 굴절률 1.33 유리 재질에 파도(`waves:` 0..2), 물에 잠긴 면과 물가 띠는 젖는다.
  - `color:` [r, g, b] 물 색, `clarity:` 0.1..100 m(빛이 그 깊이에서 물 색으로 바뀜).
  - 몸체가 수면을 지나가면 동심원 물결이 퍼진다(16개까지). 빠르게 들어가면 `splash: true`(기본)일 때 'water_splash' 파티클로 물보라가 튄다.
- 바람: 천의 각 삼각형을 면 방향으로 민다(바람을 정면으로 받는 면일수록 세게).
- 움직이는 발판: 키네마틱(스크립트로 움직이는 발판)이나 동적 몸체 위에 선 `character`는 발판의 속도만큼 같이 움직인다. 앉기는 `physics.capsule(id, height: 1.0)`처럼 캡슐 높이를 바꾸면 된다.

### 차량 (vehicle)

동적 몸체 하나를 레이캐스트 차량으로 만든다. 바퀴는 차체 기준 위치(미터, 앞이 +Z)이고 앞쪽(z > 0) 바퀴가 조향한다.

```ruby
def start
  physics.body(entity.id, type: :dynamic, mass: 1200)
  physics.vehicle(entity.id, wheels: [[-0.9, -0.3, 1.4], [0.9, -0.3, 1.4], [-0.9, -0.3, -1.4], [0.9, -0.3, -1.4]],
                  radius: 0.35, suspension: 0.35, engine: 4000, drive: :all)
  camera.follow(entity.id, offset: [0, 3, -8])
end

def update(dt)
  physics.drive(entity.id, throttle: input.axis(:s, :w), steer: input.axis(:a, :d), brake: input.down?(:space) ? 1 : 0)
end
```

| 옵션 | 기본값 | 뜻 |
|---|---|---|
| `radius` / `suspension` | 0.35 / 0.3 m | 바퀴 반지름 / 서스펜션 길이 (광선 길이 = 둘의 합) |
| `stiffness` / `damping` | 30000 / 3000 | 스프링 N/m / 댐퍼 N·s/m. 무거운 차는 더 크게 |
| `engine` / `brake` | 4000 / 8000 N | 구동력 합계 / 제동력 합계 |
| `steer` | 0.6 rad | 최대 조향각 |
| `grip` | 1.2 | 옆 미끄러짐을 막는 마찰 계수(하중 × grip까지) |
| `drive` | `:all` | 구동 바퀴 `:rear` / `:front` / `:all` |

- `physics.drive`의 throttle −1..1(음수 후진), steer −1..1(+1 오른쪽), brake 0..1. 값은 다음 `drive`까지 유지된다.
- 바퀴는 따로 그리지 않는다. 바퀴 모델은 차체의 자식으로 두고 스크립트로 돌린다. `physics.remove_vehicle(id)`로 해제한다.

**엔진·변속기·타이어 (사실적인 주행)**

```ruby
physics.vehicle(car, wheels: wheels, torque: 400, gears: [3.5, 2.1, 1.4, 1.0, 0.8], final_drive: 3.6, max_rpm: 6500, anti_roll: 8000)
s = physics.vehicle_state(car)   # {rpm:, gear:, speed:, grounded:} (gear -1 = 후진, speed m/s)
```

- `torque` > 0 (N·m): 평평한 `engine` 힘 대신 엔진 + 자동 변속기를 쓴다. 토크 곡선은 `max_rpm`의 60%에서 최대이고 `max_rpm`에서 끊긴다(rev limiter). rpm이 90%를 넘으면 한 단 올리고 45% 아래면 내리며, 바꾸는 0.3초 동안 힘이 줄어든다. 서 있을 때(1 m/s 미만) `throttle`을 음수로 하면 후진(1단 비율)이고, 앞으로 달리는 중에 음수면 브레이크다.
- 타이어 옆 힘은 미끄러지는 각도에 따라 Pacejka 모양 곡선을 따르고(빠를수록 미끄러지며 돌 수 있음), 걷는 속도에서는 옆 미끄러짐을 그냥 없앤다. 앞뒤 힘과 합친 크기는 `grip x 하중`을 넘지 않는다(구동력이 넘치면 휠스핀처럼 덜 밀림).
- `anti_roll` (N/m): 같은 축(같은 z, 반대편)의 두 바퀴 서스펜션을 묶어 코너에서 덜 기운다.
- `type: :tank`: 바퀴 각도 없이 좌우를 다르게 굴려 돈다(`steer`만 주면 제자리 회전). 옆 마찰은 궤도가 미끄러지도록 0.35배.
- `type: :bike`: 바퀴 두 개(앞 z>0이 조향)로 서 있도록 균형 토크를 주고, 속도에 따라 회전 방향으로 기운다(`lean` 0..1).
- PhysX Vehicle2 SDK를 쓰지 않는 엔진 자체 raycast 차량이다.
### 부서지는 물체 (breakable)

미리 조각낸 모델(블렌더 Cell Fracture 등)을 조각마다 Dynamic 몸체로 둔 프리팹으로 저장해 두고, 원본에 연결한다.

```ruby
def start
  physics.body(entity.id, type: :dynamic, mass: 5)
  physics.breakable(entity.id, prefab: 'Assets/Prefabs/VaseBroken.e999prefab', impulse: 15)
end

def on_break(pieces)          # 객체 스크립트: 부서지기 직전 (pieces = 생성 핸들)
  audio.play('Assets/Audio/glass.wav', position: entity.world_position)
end
# Engine.rb: def on_break(id, pieces)
```

- 이 물체가 받은 접촉 세기(`contact.impulse`, N·s)가 `impulse` 이상이면 원본을 지우고 같은 위치에 프리팹을 생성한다. `physics.unbreakable(id)`로 해제한다.
- 조각은 원본의 회전(원본이 최상위 물체일 때)과 속도(선속도 + 회전으로 생기는 속도)를 이어받는다. 폭발과 함께 쓰려면 `on_break`에서 `physics.explode`를 부른다.
- 직접 생성할 때도 `scene.spawn(프리팹, position:, from: id)`로 같은 상속을 쓸 수 있다.

**실행 중 조각내기**: 미리 조각낸 prefab 없이 `physics.breakable(id, pieces: 12, impulse: 30)`이면 부서질 때 그 모델을 Voronoi 칸 12개로 잘라 조각마다 dynamic convex body로 만든다. 바깥면은 원래 texture를 그대로 쓰고, 잘린 면은 모델의 convex hull 안쪽만 막는다(`Inside` 재질, 1 m마다 한 번 반복하는 평면 UV). 오목한 모델은 오목한 곳도 막혀 보인다. 조각은 모델 옆에 `<이름>__fracture_<개수>_<seed>_<번호>.E999`로 저장해 두고 다음부터 다시 쓴다. 스크립트에서 바로 `scene.fracture(id, 8, seed: 3)`도 된다(조각 group이 StudioSpawn으로 돌아오고 원래 물체는 사라진다). `on_break(id, pieces)`는 prefab 방식과 같다.
### 관절 (joint)

두 몸체(또는 몸체와 월드)를 잇는다. 만들 때의 앵커점(월드 좌표, 기본은 첫 몸체 위치)과 축을 기준으로 하며, 핸들(정수)을 돌려준다.

```ruby
def start
  door  = find('Door').id
  lamp  = find('Lamp').id
  crate = find('Crate').id
  physics.body(door, type: :dynamic, mass: 20)
  physics.hinge(door, nil, anchor: [-0.5, 1, 0], axis: [0, 1, 0], limits: [radians(-100), radians(100)])
  physics.rope(lamp, nil, anchor: [0, 4, 0], length: 1.5)                 # 천장에 매달린 등
  @glue = physics.fixed(crate, door, break_force: 500)                       # 500 N 넘으면 끊어짐
  physics.hinge(find('Wheel').id, nil, axis: [1, 0, 0], motor: 6, motor_force: 200)   # 모터로 도는 바퀴
end

def on_joint_break(handle)
  audio.play('Assets/Audio/snap.wav') if handle == @glue
end
```

| 함수 | 움직임 | 옵션 |
|---|---|---|
| `physics.fixed(a, b)` | 붙어서 같이 움직임 | `break_force`, `break_torque` |
| `physics.hinge(a, b, axis:)` | 축을 중심으로 회전(문, 바퀴) | `limits: [최소, 최대]` 라디안, `motor:` 속도(rad/s) + `motor_force:` |
| `physics.slider(a, b, axis:)` | 축을 따라 미끄러짐(서랍, 엘리베이터) | `limits: [최소, 최대]` 미터, `motor:` 속도(m/s, a가 +축으로) + `motor_force:` N |
| `physics.ball(a, b)` | 모든 방향으로 회전(어깨, 매달린 간판) | `cone:` 최대 기울기 라디안 |
| `physics.rope(a, b, length:)` | a의 중심과 앵커 사이 거리가 `length` 이하(`min:` 이상) | |
| `physics.spring(a, b, length:, stiffness:, damping:)` | a의 중심을 앵커 쪽으로 당기는 용수철 | |

- b를 `nil`로 두면 월드에 고정된다. 정적 몸체끼리는 이을 수 없다(최소 한쪽은 동적 또는 키네마틱).
- `physics.joint(:hinge, a, b, ...)`로 같은 옵션을 직접 줄 수 있다. `collide: true`면 이어진 두 몸체끼리도 충돌한다.
- `break_force`(N) / `break_torque`(N·m)를 넘으면 끊어지고, `on_joint_break(handle)`이 Engine.rb와 두 몸체의 스크립트에 한 번 온다. `physics.joint_broken?(handle)`로 확인한다.
- `physics.remove_joint(handle)`로 지운다. 몸체가 다시 만들어지면(옵션 변경 등) 관절도 다시 만들어진다. 최대 1024개.
- 슬라이더 모터는 아직 없다.

### 천 (cloth)

모델 노드의 파트 하나를 XPBD 천으로 시뮬레이션한다. 커튼, 깃발, 테이블보처럼 정적이거나 스크립트로 움직이는 모델, 그리고 스킨 캐릭터의 옷 파트에 쓴다.

```ruby
def start
  @curtain = find('Curtain')
  cloth.attach(@curtain.id, part: 0, pin: 0.02)   # 파트 높이의 위쪽 2%를 노드에 고정, 나머지는 자유
end

def update(dt)
  cloth.grab(@curtain.id, [0, 1, 0], radius: 0.3) if input.pressed?(:g)   # 점에서 가장 가까운 입자를 잡음
  cloth.drag(@curtain.id, [0.5, 1.2, -0.5]) if input.down?(:g)              # 잡은 입자를 끌기
  cloth.release(@curtain.id) unless input.down?(:g)
end
```

| 옵션 | 범위 | 뜻 |
|---|---|---|
| `part` | 0..65535 | 모델 안 파트 번호(`.E999`의 오브젝트 순서) |
| `pin` / `pin_strength` | 0..1 | 위쪽에서 고정할 높이 비율 / 고정 세기(1 = 노드를 그대로 따라감) |
| `strength` | 0..1 | 나머지 입자를 원래 모양에 붙이는 세기. 0 = 자유로운 천, 0.05 = 당기면 늘어났다 돌아오는 천 |
| `max_stretch` | 1..10 | 변이 늘어날 수 있는 최대 배율(늘어남 한계) |
| `stiffness` | 0..1 | 늘어남 유연도(m/N). 0 = 안 늘어나는 변, 클수록 고무처럼 |
| `bend` | 0..10 | 접힘 유연도. 클수록 부드럽게 접힘 |
| `damping` | 0..1 | 1/60초마다 잃는 속도 비율(공기 저항) |
| `thickness` / `friction` | 0..1 | 충돌 두께(m) / 마찰 |
| `ground` | true / false | 천 아래 첫 정적 면을 바닥으로 사용 |

- 충돌: 캡슐 콜라이더(`character`), 구 모델(Sphere), 바닥, 그리고 상자·볼록 껍질·정적 삼각형 메시(PhysX 침투 질의)와 충돌한다. 트리거와 천을 붙인 물체 자신은 제외한다. `self_collision: 0.01`(m)이면 이웃이 아닌 입자끼리 그 거리만큼 떨어져 접힌 천이 자기 자신을 통과하지 않는다(입자 단위라 아주 빠르거나 성긴 천은 사이로 빠질 수 있다). 서로 다른 천끼리는 충돌하지 않는다.
- 렌더링: RT는 시뮬레이션한 파트를 그리고 BLAS를 매 프레임 갱신한다. Raster도 시뮬레이션한 정점(위치와 노멀)을 그리고 그림자도 따라간다. Raster의 모션 벡터에는 천 자체의 흔들림도 들어가 TAA가 번지지 않는다.
- 스킨 캐릭터(뼈가 있는 모델)에도 붙는다. 이때 고정·`strength`의 목표는 애니메이션된(스키닝된) 정점 위치라서 천이 몸을 따라 움직이고, 당겼다 놓으면 몸 쪽으로 돌아간다. 옷을 천으로 쓰려면 Blender에서 그 옷(스타킹 등)을 별도 메시로 분리해 내보내야 한다(파트 하나가 통째로 천이 된다). 천 파트는 스키닝 대신 시뮬레이션 결과로 그려진다.
- 스킨 캐릭터의 천은 모델링된 자리보다 3 mm 넘게 안쪽(피부 쪽)으로 들어가지 않는다. 그래서 옷이 피부를 뚫고 깜빡이거나 줄무늬가 생기지 않는다. `skin_depth: 0.005`로 바꾸거나 `0`으로 끈다. 마우스로 잡은 입자 하나만 예외다.
- **출렁임(jiggle)**: `cloth.jiggle(id, bones: ['J_Sec_L_Bust1', 'J_Sec_R_Bust1'], part: 0, stiffness: 0.25, damping: 0.03)`. 그 뼈(와 자식 뼈)에 skin weight가 있는 정점만 움직이고 나머지는 피부에 그대로 붙어 있다. 정점마다 weight만큼 부드러운 tether로 피부 위치를 따라가서, 몸이 갑자기 움직이면 늦게 따라오며 출렁이다가 제자리로 돌아온다. `stiffness`가 클수록 단단하다(0..1). 몸 전체 파트에 걸면 그 파트 정점 수만큼 계산한다.
- **머리카락 가닥(hair strand)**: `cloth.hair(id, part: 2, root: 0.05, bones: { 'Head' => 0.1 })`. UV의 v가 `root` 이하인 정점(가닥 뿌리)은 머리에 붙어 있고 나머지 가닥은 흔들리며 뼈 capsule과 부딪힌다. HairConverter로 만든 curve 머리카락(가닥마다 관 모양, v가 뿌리 0 → 끝 1)과 v가 머리카락 결을 따르는 hair card 모두 쓸 수 있다. 끝이 v=1 쪽이 아니라면 `cloth.attach(..., pin_uv: -0.05)`로 반대쪽을 고정한다.
- **밧줄(rope)**: `cloth.rope(id, from: [post_id, [0, 2, 0]], to: [nil, [2, 2, 0]])`. 긴 관 모양 모델의 양 끝(붙일 때 그 world 좌표 근처 `radius` 안의 정점)을 다른 node나 그 자리에 묶는다. 묶인 node가 움직이면 끝이 따라가고, 줄은 처지고 흔들리며 물체에 걸린다. 일반 cloth에도 `anchors: [{at: [x, y, z], to: id, radius: 0.03}]`로 쓸 수 있다(움직이는 깃대의 깃발 등). 줄이 물체를 끌어당기지는 않으므로 몸체끼리 실제로 매달려야 하면 `physics.rope`(거리 joint)를 함께 쓴다.- **찢어짐(tear)**: `cloth.attach(..., tear: 1.5)`. 변이 원래 길이의 1.5배를 넘으면 영원히 끊어지고, 그 변에 붙은 삼각형은 Raster와 RT 화면에서 사라진다(index만 degenerate로 바꾸므로 정점 수는 그대로). CPU에서 계산한다. `max_stretch`는 tear보다 0.25 이상 크게 자동으로 맞춘다.
- **천끼리 충돌**: 기본으로 켜져 있다(`collide_cloth: true`). 같은 장면의 다른 천 입자를 작은 구로 보고 `thickness`만큼 떨어뜨린다(치마가 스타킹을, 셔츠가 안쪽 옷을 뚫지 않음). 천이 둘 이상이면 그 천들은 CPU에서 계산한다.
- GPU에서 계산하던 큰 천 근처에 convex hull이나 triangle mesh가 오면 그 천은 CPU로 넘어가 그 모양과도 부딪힌다.- **말랑한 물체(soft body)**: `cloth.soft(id, part: 0, pressure: 1)`. 닫힌 메시(슬라임·젤리·쿠션)를 rest 부피 x `pressure`(0..10)로 유지한다(XPBD 부피 constraint). 떨어지면 찌그러졌다가 다시 둥글게 돌아온다. `squish`(늘어남 유연도), `stiffness`(제자리로 돌아가는 tether 0..1). `cloth.attach`의 `pressure:` / `volume_compliance:`, `soft_bones:` / `soft_stiffness:`로 직접 조합할 수도 있다. 부피 유지는 CPU에서 계산한다. 메시가 닫혀 있지 않으면 부피가 의미 없다.- 큰 천(입자 8192개 이상)은 그래픽카드에서 계산한다(측정: 16384개 7.3 ms → 2.9 ms, 65536개 30 ms → 4.9 ms). 그보다 작은 천은 CPU가 더 빨라 CPU에서 계산한다. 그래픽카드에서는 캡슐·구·상자·바닥·자기 충돌·피부 깊이를 계산하고, 볼록 껍질·삼각형 메시가 가까이 오면 그 천은 CPU로 넘어간다. 처음부터 CPU를 쓰려면 `gpu: false`. 그래픽카드 계산이 실패하면 그 천은 자동으로 CPU로 넘어간다.
- `bones: { 'LeftUpperLeg' => 0.06, 'LeftLowerLeg' => 0.05 }`: 뼈에서 첫 자식 뼈까지 반지름(m) 캡슐을 만들어 천을 밀어낸다(다리에 감긴 천이 다리를 뚫지 않게). 반지름은 피부보다 살짝 작게 둔다.
- 마우스로 잡기: `cloth.grab_mouse(id, radius: 0.05)`가 게임 커서 아래 광선에서 가장 가까운 입자를 잡고, `cloth.drag_mouse(id)`가 같은 깊이에서 커서를 따라 끈다. `cloth.release(id)`로 놓는다. 임의 광선은 `cloth.grab_ray(id, origin, direction, radius:)` / `cloth.drag_ray(id, origin, direction)`.

```ruby
# 스타킹(VrmToGlb --stocking으로 만든 14번 파트): 다리에 붙어 있다가 마우스로 잡아 늘리면 원뿔처럼 늘어나고, 놓으면 다리로 돌아간다.
def start
  @girl = find('Girl')
  cloth.attach(@girl.id, part: 14, pin: 0.12, strength: 0.6, max_stretch: 3, ground: false,
               bones: { 'J_Bip_L_UpperLeg' => 0.03, 'J_Bip_L_LowerLeg' => 0.025 })   # 윗단 12%는 다리에 고정
end

def update(dt)
  cloth.grab_mouse(@girl.id) if input.pressed?(:mouse_left)
  cloth.drag_mouse(@girl.id) if input.down?(:mouse_left)
  cloth.release(@girl.id) unless input.down?(:mouse_left)
end
```
- 천은 최대 64개, 파트당 정점 200,000개까지다. CPU에서 풀기 때문에 정점 수천 개 단위를 권장한다.

`on_collision(other_id)` (객체 스크립트)와 `on_collision(a,b)` (Engine.rb)는 접촉 시작 콜백이다. 접촉 정보·접촉 끝·트리거는 위 "충돌·트리거 콜백과 overlap"을 본다. 캐릭터 D6 joint·GPU ragdoll은 SkeletalAnimation.md를 참조한다.

## 배포와 검증

게임 EXE에 Game.id, 모든 Scripts/Assets, Ruby GameServices helper를 포함한다. WAV와 animation 파일은 자동으로 포함하고 editor/Qt는 제외한다. editor ZIP에는 예제와 이 문서를 포함한다.

`GameServicesRubyTests`: 저장 백업 복구/손상 격리/슬롯 경로 검사, interpolation/pause/resume/crossfade/stop.
`GameServicesTests`: 실제 Ruby 상태 전달/UI 이벤트, native UI 버튼 클릭·삭제, XAudio2 재생/정리, GPU capsule·계단·카메라 벽 회피·정적 모델 triangle collision, 실제 Application 연결.
`StudioGameSystemsSmoke`: embedded editor 실행, UI 노드와 GPU 물리, Stop/preview 복귀 및 기존 저장·복구 흐름.

큰 맵 streaming과 독립 DXR 변경은 이번 범위에 포함하지 않았다. 기존 프로젝트 파일은 v8 호환을 유지하고 새 물리/애니메이션 설정은 Scripts에 보관한다.

## 오디오 소스 노드 (2026-10-22)

에디터 계층 창의 **Audio** 버튼으로 오디오 소스 노드(primitive 8)를 만든다. 인스펙터에서 **Audio clip**(Assets 아래 .wav/.ogg/.mp3/.m4a/.wma), **Volume**(0..4), **Loop**, **3D**(노드 위치에서 재생하고 노드를 따라감), **Play on Run**, **Mix bus**(sfx/music/voice/ui)를 정한다. 이 노드가 있으면 프로젝트를 형식 11로 저장한다. Run을 시작하면 Play on Run 노드가 재생되고, 스크립트에서는 `audio.source(entity.id)`로 재생 핸들(멈췄거나 자동 재생이 아니면 nil)을, `audio.start_source(entity.id)`로 노드 설정대로 다시 재생한다. 게임 내보내기에도 그대로 적용된다.
