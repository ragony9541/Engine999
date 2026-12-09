# 스크립트 문법과 게임 만드는 법

Engine999로 게임을 만들 때 무엇을 어디에 쓰는지 정리한 안내서입니다. 게임 규칙은 전부 Ruby 스크립트로 쓰고, 에디터는 장면을 배치하고 실행하는 데 씁니다. 각 기능의 세부 옵션과 숫자 범위는 마지막의 참고 문서에 있습니다.

## 1. 전체 구조

| 파일 | 언제 실행되나 | 무엇을 쓰나 |
|---|---|---|
| `Scripts/Engine.rb` | 프로젝트에 하나, 항상 실행 | 그래픽 설정, 게임 전체 규칙(퀘스트, 화면 UI, 저장) |
| `Scripts/Player.rb` 같은 객체 스크립트 | Inspector의 Script에 연결한 물체마다 하나씩 실행 | 그 물체의 동작. `entity`가 자기 자신 |

스크립트에는 아래 메서드만 정의하면 엔진이 알아서 부릅니다. 필요 없는 것은 쓰지 않아도 됩니다.

| 메서드 | 불리는 때 |
|---|---|
| `configure_graphics` | 시작할 때 (`Engine.rb`). 에디터 미리보기도 이 내용을 읽음 |
| `start` | Run을 시작할 때 한 번 |
| `update(dt)` | 매 프레임. `dt`는 지난 프레임부터 흐른 초 |
| `on_collision(other_id)` | 객체 스크립트: 다른 물체와 닿기 시작할 때 |
| `on_collision(a, b)` | `Engine.rb`: 물체 둘이 닿기 시작할 때 |

- 한 프레임의 실행 순서: 게임 UI 입력 → `gameplay` → `Engine.rb`의 `update` → 객체 스크립트의 `update` → 길찾기 → 컷신 → 애니메이션 → 카메라.
- 편집 중에는 게임 코드가 돌지 않습니다. `start`와 `update`는 Run을 눌러야 실행됩니다.
- 스크립트는 VS Code에서 고칩니다(에디터의 **Open in VS Code**). 실행 중 Ctrl+S로 저장하면 바뀐 코드가 바로 적용되고 변수 값은 유지됩니다. 단, `start`는 다시 불리지 않으므로 초기화 코드를 고쳤다면 Stop 후 다시 Run하세요.

## 2. 게임을 만드는 순서

1. **New project…** 에서 Empty scene이나 Starter로 프로젝트를 만듭니다.
2. 장면을 배치합니다. 바닥, 모델, 조명, 시작 카메라를 놓습니다.
3. 물체 이름을 정합니다. 스크립트에서 이 이름으로 찾습니다. (예: `Player`, `Door`)
4. 물리를 지정합니다. Inspector의 **GPU rigid body**에서 바닥과 벽은 Static으로 둡니다. **눈에 보이는 바닥이라도 물리를 지정하지 않으면 캐릭터가 통과해 떨어집니다.**
5. `Engine.rb`의 `configure_graphics`에서 그래픽 프리셋을 고릅니다.
6. 플레이어 스크립트를 만들어 물체에 연결합니다. 이동부터 확인하세요.
7. 물체별 동작을 스크립트로 하나씩 붙이고, 그때마다 Run으로 확인합니다.
8. 게임 규칙(퀘스트, UI, 저장)을 `Engine.rb`에 씁니다.
9. **Save and validate project**로 검사한 뒤 게임으로 내보냅니다. (`Exporting.md`)

## 3. 작은 게임 하나 완성하기

플레이어가 걸어 다니고, 문을 열고, 수정을 주우면 저장되는 게임입니다. 장면에 `Player`, `Door`, `Crystal`이라는 이름의 물체와 Static 바닥이 있다고 가정합니다.

**Scripts/Player.rb** (`Player`에 연결). `character`가 물리 몸체, 이동, 점프를 한 번에 설정합니다.

<!-- run -->
```ruby
# Player.rb
def start
  @controller = character(speed: 4, jump: 5).camera_relative(camera)
  camera.orbit(entity.id, input: input, distance: 4.5, height: 0.55)
end

def update(dt)
  @controller.speed = input.down?(:shift) ? 7 : 4   # WASD 이동, Space 점프는 @controller가 처리
  @controller.update(dt)
  entity.rotation[1] = @controller.heading if @controller.moving
end
```

**Scripts/Door.rb** (`Door`에 연결). 가까이에서 E를 누르면 열리고 닫힙니다.

<!-- run -->
```ruby
# Door.rb
def start
  @player = find('Player')
  @closed_angle = entity.rotation[1]
  @open = false
end

def update(dt)
  @open = !@open if input.pressed?(:e) && distance(entity.world_position, @player.world_position) < 2.5
  target = @closed_angle + (@open ? radians(90) : 0)
  entity.rotation[1] = lerp(entity.rotation[1], target, 1 - Math.exp(-8 * dt))
end
```

**Scripts/Engine.rb**. 게임 전체 규칙입니다.

<!-- run -->
```ruby
# Engine.rb
def configure_graphics
  graphics.preset = :high
end

def start
  @player = find('Player')
  crystal = find('Crystal')
  gameplay.vitals(@player.id, health: 100, faction: 'player')
  if gameplay.item_count('crystal') == 0        # 저장에서 불러온 뒤에는 다시 두지 않음
    gameplay.interactable(crystal.id, label: 'E: 수정 줍기', once: true) do |_, target|
      gameplay.give('crystal')
      scene.destroy(target)
      state.save
    end
  end
  ui.button('quit', '처음부터', rect: [1100, 20, 160, 40])
end

def update(dt)
  ui.progress('hp', gameplay.health(@player.id) / 100.0, rect: [20, 20, 260, 24])
  ui.label('tip', gameplay.interaction_label(@player.id) || "수정: #{gameplay.item_count('crystal')}개", rect: [20, 60, 400, 36])
  gameplay.interact(@player.id) if input.pressed?(:e)
  if ui.clicked?('quit')
    state.delete
    state.clear
    gameplay.restore_state
  end
end
```

## 4. 문법 규칙

| 항목 | 규칙 | 예 |
|---|---|---|
| 좌표, 색 | 배열. 위치는 미터, 색은 0..1 | `[1, 0, 2]`, `[1, 0.5, 0]` |
| 방향 | Y가 위쪽 | `[0, 1, 0]` |
| 회전 | **라디안**. Inspector만 도 단위 | `radians(90)` |
| 켜기, 끄기 | `true` / `false` (소문자) | `graphics.raster.ssr = true` |
| 선택지 | 콜론으로 시작하는 심볼 | `type: :dynamic`, `:ultra` |
| 옵션 인수 | `이름: 값`. 순서 상관없고 생략 가능 | `audio.play(path, volume: 0.5)` |
| 물체 지정 | 대부분의 API는 물체가 아니라 **번호(id)** 를 받음 | `physics.move(door.id, [0, 0, 1])` |
| 질문 메서드 | `?`로 끝나면 true/false를 돌려줌 | `input.down?(:w)`, `gameplay.alive?(id)` |
| 파일 경로 | 프로젝트 기준 `Assets/...`, `/` 사용 | `'Assets/Audio/hit.wav'` |

### 물체 찾기

번호 대신 이름으로 찾으세요. 번호를 코드에 직접 쓰면 물체를 다시 만들 때 틀어집니다.

```ruby
door  = find('Door')          # 이름이 같은 첫 물체. 없으면 nil
coins = find_all('Coin')      # 이름이 같은 물체 모두
same  = entity_by_id(door.id) # 번호로 찾기. 없으면 nil
door.position[1] += 1         # 찾은 물체는 entity처럼 쓸 수 있음
```

찾은 물체와 `entity`에는 `id`, `name`, `position`, `rotation`, `scale`, `color`, `world_position`이 있습니다. `position`은 부모 기준이고 `world_position`은 장면 전체 기준이며 읽기 전용으로 쓰세요. 프리팹으로 새로 만든 물체는 프리팹 안에서 정한 이름으로 찾을 수 있습니다.

### Inspector에서 값 조절하기 (param)

속도나 점프 높이처럼 자주 바꾸는 숫자는 코드에 박지 말고 `param`으로 선언하세요. 객체 스크립트 맨 위(메서드 밖)에 쓰면, 그 스크립트를 연결한 물체의 Inspector에 칸이 생깁니다. 숫자는 입력칸(범위를 주면 슬라이더도), `true` / `false`는 체크박스, 글자와 심볼은 입력칸입니다.

```ruby
param :speed, 4.0, 0..20      # Inspector: Speed (슬라이더 0..20). @speed에 들어감
param :jump_height, 1.5       # Jump height
param :lives, 3               # 정수
param :can_fly, false         # 체크박스
param :title, 'Hero'          # 글자

def update(dt)
  entity.position[0] += @speed * dt
end
```

- 값의 종류는 기본값을 따릅니다. `4.0`은 소수, `4`는 정수입니다.
- Inspector에서 바꾼 값만 물체에 저장됩니다(굵은 이름). ↺ 버튼이나 기본값을 다시 입력하면 지워지고, 그 뒤로는 스크립트의 기본값을 따릅니다.
- 같은 스크립트를 쓰는 물체를 여러 개 선택하고 바꾸면 모두 같은 값이 됩니다. 물체마다 다르게 하려면 하나씩 선택하세요.
- 범위(`0..20`)를 주면 그 밖의 값은 범위 끝으로 맞춰집니다.
- Run 중 핫 리로드는 지금 `@speed` 값을 유지합니다. 새 기본값을 보려면 Stop 후 다시 Run 하세요.
- 스크립트에서 `param` 줄을 지우면 남은 값은 Inspector의 **Clear unused values**로 정리합니다.

### 위치 계산

위치는 배열이라서 `+`를 쓰면 더해지지 않고 **이어 붙습니다.** `[1,2,3] + [1,1,1]`은 6칸짜리 배열이 되어 오류가 납니다. 아래 함수를 쓰세요. 모든 스크립트에서 바로 부를 수 있고, 같은 이름의 메서드를 직접 정의하면 그쪽이 우선합니다.

| 함수 | 결과 |
|---|---|
| `add(a, b)` / `sub(a, b)` | 더하기 / 빼기 |
| `mul(a, 2)` | 배수 |
| `length(a)` | 길이 |
| `distance(a, b)` | 두 점 사이 거리 |
| `normalize(a)` | 길이 1로 맞춤 (길이 0이면 `[0, 0, 0]`) |
| `direction(from, to)` | from에서 to로 향하는 길이 1 방향 |
| `lerp(a, b, t)` | 사이 값. 숫자와 배열 모두 가능 |
| `move_towards(현재, 목표, 이동량)` | 목표를 지나치지 않고 다가감. 숫자와 배열 모두 가능 |
| `radians(도)` / `degrees(라디안)` | 각도 변환 |

```ruby
def update(dt)
  entity.position = move_towards(entity.position, [10, 0, 0], 3 * dt)  # 초속 3 m
end
```

### 키 이름

`input.down?(키)`는 누르고 있는 동안, `input.pressed?(키)`는 누른 순간 한 번만 true입니다.

- 글자와 숫자: `:a`..`:z`, `'1'`
- 특수 키: `:space :enter :escape :tab :backspace :delete :insert :home :end :page_up :page_down :shift :ctrl :alt :left :right :up :down :f1`..`:f12`
- 마우스: `:mouse_left :mouse_right :mouse_middle`
- 이동 입력: `input.axis(:a, :d)`는 -1, 0, 1을 돌려줍니다.
- 그 밖에: `input.mouse_delta`, `input.wheel`, `input.cursor`, `input.gamepad(0)`

에디터 실행 중에는 Esc가 Run을 멈추고, F5·F10·F11은 에디터와 VS Code의 스크립트 디버거 키와 겹칠 수 있으니 게임 조작에는 다른 키를 권장합니다.

### 결과가 나중에 오는 호출

아래 호출은 결과가 바로 나오지 않습니다. 돌려받은 값을 변수에 넣어 두고 **다음 프레임부터** 확인합니다.

| 호출 | 확인 |
|---|---|
| `physics.cast(...)` | `hit.ready?` 후 `hit.id`, `hit.distance`, `hit.position`, `hit.normal` |
| `scene.spawn(...)` | `spawned.ready?` 후 `spawned.id` |
| `nav.build(...)` | `nav.ready?` |
| `nav.path(...)` | `path.ready?` 후 `path.found?`, `path.points` |

```ruby
def update(dt)
  @hit ||= physics.cast(entity.world_position, [0, -1, 0], distance: 10, ignore: entity.id)
  if @hit.ready?
    debug.watch('바닥까지', @hit.distance)
    @hit = nil
  end
end
```

### 시간 재기

타이머 전용 기능은 없습니다. 변수에서 `dt`를 빼서 잽니다.

```ruby
def start
  @cooldown = 0
end

def update(dt)
  @cooldown -= dt
  if input.pressed?(:mouse_left) && @cooldown <= 0
    @cooldown = 0.5
    audio.play('Assets/Audio/shot.wav')
  end
end
```

### 이름이 비슷해서 헷갈리는 것

| 호출 | 뜻 |
|---|---|
| `audio.stop(id)` | 소리 하나 정지. `id`는 `audio.play`가 돌려준 번호이며 물체 번호가 아님 |
| `animation.stop` | 재생 중인 키프레임 애니메이션 **전부** 정지 |
| `skeletal.stop(id)` | 그 캐릭터의 뼈 애니메이션 정지 |
| `animation.play('이름')` | 키프레임 클립 재생. **재생 중인 다른 클립은 서서히 멈춤.** 물체 여러 개를 따로 움직이려면 3장의 문처럼 값을 직접 바꾸세요 |
| `skeletal.play(id, '클립')` | 캐릭터 하나의 뼈 애니메이션 재생. 다른 캐릭터에 영향 없음 |
| `ui.text('id', '글자')` | 이미 만든 UI의 글자를 **바꿈** |
| `input.text` | 이번 프레임에 입력한 글자를 **읽음** |
| `state.load` / `scene.load('파일')` / `animation.load('파일')` | 저장 불러오기 / 장면 전환 / 클립 파일 읽기 |

### 권장 표기

예전 표기도 계속 동작하므로 기존 프로젝트를 고칠 필요는 없습니다. 새로 쓸 때는 오른쪽을 쓰세요.

| 예전 표기 | 권장 표기 |
|---|---|
| `graphics.ssao = true` | `graphics.raster.ssao = true` |
| `graphics.rt_gi = true` | `graphics.rt.gi = true` |
| `graphics.renderer = :rt` | `graphics.use_rt = true` |
| `input.pressed?(116)` | `input.pressed?(:f5)` |
| `gameplay.vitals(3, ...)` | `gameplay.vitals(find('Enemy').id, ...)` |
| `@controller.update` | `@controller.update(dt)` |

## 5. 기능별 사용법

### 그래픽

`configure_graphics`에 값을 직접 씁니다. 에디터 미리보기가 코드를 실행하지 않고 읽기 때문에 변수, 조건문, 함수 호출은 미리보기에 반영되지 않습니다.

그래픽 품질은 엔진이 정합니다. 스크립트에는 품질 preset 한 줄과 장면 분위기만 씁니다.

```ruby
def configure_graphics
  graphics.preset = :auto              # 권장: GPU에 맞춰 :ultra / :high / :medium / :low
  graphics.target_fps = 60             # auto_quality가 맞추는 FPS (20..240)
  graphics.resolution = :window        # 창/뷰포트 크기를 따름. 고정하려면 [2560, 1440]
  graphics.time_of_day = 18.0          # 장면 분위기: 하늘·시간은 Raster와 RT에 함께 적용
  graphics.season = :autumn            # 계절(:spring / :summer / :autumn / :winter) 또는 graphics.day_of_year = 1..366
  graphics.day_length = 20.0           # 게임 하루 = 실제 20분. 해·달·별이 움직이고 날짜(달 모양)도 넘어감. 0 = 시간 정지
  graphics.clouds = 0.3
  graphics.weather = :rain             # :clear / :cloudy / :rain / :storm / :snow / :blizzard. 비·눈·구름·번개를 한꺼번에. 땅은 서서히 젖고(웅덩이) 눈은 서서히 쌓임
  graphics.puddles = 0.6               # 웅덩이 양 0..1. graphics.rain / snow / wetness / snow_cover로 따로 조절
  graphics.lightning = 0.7             # 폭풍 번개 0..1 (0 = 없음, :storm은 0.7)
  graphics.rt.exposure = 0.5           # RT에서만 적용 (자동 노출 보정)
  graphics.raster.exposure = -0.3      # Raster에서만 적용
end
```

`graphics.preset = :auto`는 RTX 40/50에서 `:ultra`(RT), RTX 20/30·Radeon·Arc에서 `:high`, 전용 메모리 6 GiB 미만에서 `:medium`, 내장 그래픽에서 `:low`를 고르고 `graphics.auto_quality`를 켭니다. 모든 preset은 Engine999 표준 그래픽 값을 먼저 적용하므로, 다른 줄이 없어도 화면이 완성되어 있습니다.

`graphics.auto_quality = true`이면 Run 중 GPU가 `target_fps`를 못 맞출 때 DLSS 단계나 렌더 해상도, bounces, SSR 같은 비싼 옵션을 한 단계씩 낮추고, 여유가 생기면 다시 올립니다. 스크립트에 적은 값보다 높아지지는 않습니다. 시작 단계는 GPU 사양(hardware tier: high / mid / low / integrated)으로 정하고, 에디터 미리보기에서는 해상도만 조절합니다. 단계별 내용은 에디터 사용 설명서의 "자동 품질"을 보세요.

세부 옵션(`graphics.raster.ssr`, `graphics.rt.bounces` 등 약 140개)은 바꾸지 않는 것을 권장합니다. 꼭 필요하면 `Docs/GraphicsReference.md`에서 줄을 복사해 preset 줄 **아래**에 붙이세요. Raster와 RT 설정은 따로 저장되고, preset 줄보다 아래에 쓴 줄이 우선합니다.

장면 분위기용 RT 옵션(RT에서만 보임)도 같은 방식으로 씁니다. 화면 색, 필름 느낌, 렌즈, 구름을 한 줄씩 바꿉니다.

```ruby
def configure_graphics
  graphics.preset = :auto
  graphics.clouds = 0.5                # 입체 구름(덮인 정도) + 구름 그림자
  graphics.rt.look = :golden_hour      # 색과 빛 스타일 (:natural / :vivid / :teal_orange ...)
  graphics.rt.film = :portra           # 필름 색 (:none / :ektar / :vision3 ...)
  graphics.rt.film_grain = 0.2         # 필름 그레인
  graphics.rt.lens = :vintage          # 렌즈 성격 (:modern / :anamorphic / :wide ...)
  graphics.rt.camera = true            # 조리개·셔터·ISO로 심도와 모션블러를 정함
  graphics.rt.aperture = 1.8
end
```

값과 범위는 `Docs/GraphicsReference.md`의 "입체 구름", "룩·필름", "물리 카메라", "렌즈" 부분에 있습니다.
### 이동과 물리

```ruby
def start
  physics.body(entity.id, type: :dynamic, mass: 5)   # :none / :static / :dynamic / :kinematic
  physics.impulse(entity.id, [0, 3, 0])
end
```

| 만들 것 | 쓸 것 |
|---|---|
| 조작하는 캐릭터 | `character(speed:, jump:)` (3장 참고) |
| 굴러가고 떨어지는 물체 | `:dynamic`, `physics.force`, `physics.impulse`, `physics.velocity` |
| 스크립트로 옮기는 발판, 문 | `:kinematic` 몸체를 주고 `entity.position`을 변경 |
| 움직이지 않는 벽, 바닥 | `:static`. 복잡한 모델은 `physics.mesh(id)`로 실제 모양 충돌 |
| 맞았는지 검사 | `physics.cast`, `on_collision(other, contact)` (contact.impulse = 세기), `on_collision_end` |
| 지나가면 알리는 영역 (문 앞, 골인 지점) | `physics.body(id, type: :static, trigger: true)` 후 `on_trigger_enter` / `on_trigger_exit` |
| 범위 안의 물체 찾기 (폭발 범위) | `physics.overlap(center, radius)` → 다음 프레임 `ids` |
| 서로 통과시키기 (아군 총알) | `physics.layer(id, 2)`, `physics.collide_layers(1, 2, false)` |
| 굴러가는 모델을 실제 모양으로 | `physics.convex(id)` (볼록 껍질) |
| 축 고정, 공기 저항, 슬로모션 | `physics.lock`, `physics.damping`, `physics.time_scale = 0.2` |
| 문 경첩, 밧줄, 스프링, 끊어지는 연결 | `physics.hinge`, `physics.rope`, `physics.spring`, `physics.fixed(a, b, break_force: 500)`, `on_joint_break` |
| 폭발, 물에 뜨기, 바람 | `physics.explode(center, radius:, impulse:)`, `physics.water(height:)`, `physics.wind = [x, y, z]` |
| 보이는 물, 물결 | `physics.water(height: 0, visible: true, area: [x0, z0, x1, z1], waves: 0.5)` |
| 피·페인트 튀김과 자국 | `physics.particle_system('blood', preset: :blood)`, `physics.splash('blood', position: p, direction: d)`, `physics.clear_stains` |
| 자동차 | `physics.vehicle(id, wheels: [...])`, 매 프레임 `physics.drive(id, throttle:, steer:, brake:)` |
| 세게 맞으면 부서지는 물체 | `physics.breakable(id, prefab: '조각.e999prefab', impulse: 15)`, `on_break` |
| 커튼, 깃발 같은 천 | `cloth.attach(id, pin: 0.02)`, `cloth.grab` / `drag` / `release` |
| 캐릭터 옷(스타킹)을 마우스로 잡아 늘리기 | `cloth.attach(id, part:, strength: 0.4, bones: {...})`, `cloth.grab_mouse` / `drag_mouse` / `release` |
| 적의 길찾기 | `nav.build`, `nav.path`, `nav.walk` |

`:dynamic` 물체의 위치는 물리가 정합니다. 옮기려면 `entity.position`을 바꾸지 말고 `physics.teleport`나 `physics.move`를 쓰세요.

물리 몸체는 자식 물체에도 지정할 수 있어서 발판 여러 개를 묶은 프리팹도 그대로 충돌합니다. `:static`과 `:kinematic` 자식은 부모를 따라 움직입니다. `:dynamic` 자식은 물리가 위치를 정하므로 부모가 움직여도 따라가지 않습니다. 충돌 크기에는 부모의 크기까지 반영되지만, 크기가 축마다 다른 부모 아래에서 자식을 돌리면 충돌 상자는 근사치가 됩니다. 조명·카메라·그룹 노드에는 몸체를 지정할 수 없습니다.

### 카메라

```ruby
def start
  camera.follow(entity.id, offset: [0, 3, -6])    # 뒤따라가기
  # camera.orbit(entity.id, input: input)         # 오른쪽 마우스로 돌리기
  # camera.look_at([0, 2, -5], [0, 1, 0])         # 고정 시점
  camera.fov = 60
end
```

### 2D 게임

**Scene → 2D scene**을 켜면 장면이 2D가 됩니다. 2D 장면에서는 다음처럼 바뀝니다.

- 정사영 카메라로 그립니다. 카메라의 **Camera size**는 화면 높이의 절반을 월드 단위로 정합니다.
- 배경은 단색입니다(**2D background colour...**).
- 물리는 X/Y 평면에서만 움직입니다. Z 위치와 X/Y 축 회전은 잠깁니다.

**Scene → Add → Sprite / Tilemap**으로 2D 물체를 넣습니다.

| 물체 | Inspector에서 정하는 것 |
|---|---|
| Sprite | 이미지(Albedo), Normal map, Fit image aspect, 스프라이트 시트 칸 수(Sheet frames), 프레임, 애니메이션, 피벗, 뒤집기, Pixel art(점 샘플링), 투명도, 그리기 순서(Layer, Order), Parallax, 9-slice, 2D light(Lit, Casts shadow) |
| Tilemap | `.e999tilemap` 파일(New tilemap...), Paint tiles로 클릭·드래그해서 칠하기(Ctrl+Z로 한 획씩 되돌림), Parallax, 2D light(Lit, Casts shadow) |
| Point light / Spot light | 2D 장면에서는 2D 조명입니다. 색, 밝기(Intensity), 거리(Range), Spot 각도, 그림자(Casts shadow). Spot은 +X를 비추고 Rotation Z로 돌립니다 |

- **크기**: Sprite는 Scale X×Y 월드 단위로 그려지고, Tilemap은 타일 하나가 Scale X×Y입니다. 16픽셀 타일을 1 단위로 두는 것이 기본입니다.
- **충돌**: Tilemap에 Static 몸체를 주면 파일의 `solid` 목록에 있는 타일만 충돌합니다. `oneway` 목록의 타일은 one-way 발판입니다. 위에 설 수 있고, 아래에서 점프하거나 옆에서 걸어 들어오면 통과합니다.
- **Parallax**: 카메라를 따라 움직이는 비율입니다. 1이면 보통, 0.5면 먼 배경, 0이면 화면에 고정(하늘)입니다. 그림에만 적용되고 물리 위치는 그대로입니다.
- **9-slice**: Sprite 이미지의 테두리 폭(L, R, T, B, 픽셀)을 주면 모서리는 크기를 유지하고 가장자리와 가운데만 늘어납니다. 모서리 크기는 `px/unit`(월드 1 단위당 이미지 픽셀, 기본 16)로 정해집니다. 창, 패널, 길이가 다른 발판에 씁니다.
- **그리기 순서**: Layer가 높은 쪽이, 같으면 Order가 높은 쪽이 위에 그려집니다.
- **조명**: 2D 장면에 조명이 하나라도 있으면 Lit인 Sprite와 Tilemap은 ambient 색(2D 메뉴의 2D ambient light...)과 닿는 조명의 합으로 그려집니다. Casts shadow를 켠 물체가 빛을 막습니다. 스크립트에서 조명을 움직이려면 조명 물체를 `find`로 찾아 위치를 바꾸세요.

<!-- run -->
```ruby
# Player.rb (2D) - Player.png 시트는 4×2칸: 0-1 서기, 2 점프, 4-7 달리기
def start
  physics.body(entity.id, type: :dynamic, friction: 0, restitution: 0)
  physics.capsule(entity.id, radius: 0.3, height: 0.9)
  camera.follow(entity.id, offset: [0, 1, -10], collision: false)   # 2D 카메라는 z = -10에서 +Z를 봄
  camera.size = 6                                                    # 화면 높이의 절반 (월드 단위)
end

def update(dt)
  x = input.axis(:a, :d)
  physics.move(entity.id, [x * 6, 0, 0])
  physics.jump(entity.id, [0, 9, 0]) if input.pressed?(:space) && physics.grounded?(entity.id)
  sprite.flip(entity, x: x < 0) if x != 0
  if !physics.grounded?(entity.id) then sprite.frame(entity, 2)
  elsif x != 0 then sprite.play(entity, first: 4, count: 4, fps: 12)
  else sprite.play(entity, first: 0, count: 2, fps: 3)
  end
  tilemap.set(find('Coin'), 3, 2, -1) if input.pressed?(:e)   # 타일 (3열, 2행)을 비움
end
```

| 할 일 | 쓸 것 |
|---|---|
| 프레임 고정 / 애니메이션 | `sprite.frame(id, n)`, `sprite.play(id, first:, count:, fps:, loop:)`, `sprite.stop(id)` |
| 좌우·상하 뒤집기, 투명도, 그리기 순서 | `sprite.flip(id, x: true)`, `sprite.alpha(id, 0.5)`, `sprite.layer(id, 5, 0)` |
| 타일 바꾸기 (부수기, 문 열기) | `tilemap.set(id, column, row, tile)` (-1 = 빈칸, 충돌도 바로 바뀜) |
| 월드 좌표 → 타일 칸 | `tilemap.cell(point, origin: [x, y], size: [1, 1])` → `[column, row]` (origin = Tilemap 위치) |
| 카메라 확대 / 축소 | `camera.size = 4` (작을수록 가까이) |

`play`를 같은 값으로 다시 부르면 이어서 재생하므로 위 예제처럼 매 프레임 불러도 됩니다. 값이 다르면 그 애니메이션의 첫 프레임부터 시작합니다. 완성된 예는 새 프로젝트의 **2D platformer** 템플릿(`Scripts/Player.rb`)에 있습니다.

`.e999tilemap`은 텍스트 파일입니다.

```
E999TILEMAP 1
tileset "Assets/Sprites/Tiles.png"   타일 이미지 (프로젝트 폴더 기준)
tile 16 16                           타일 한 칸의 픽셀 크기
size 84 16                           열 수, 행 수 (각 1..4096)
solid 0-4 6                          충돌하는 타일 번호
oneway 3                             (선택) one-way 발판 타일 번호 (solid에도 있으면 one-way가 우선)
data                                 위 행부터, 타일 번호 (왼쪽 위 칸부터 0, 1, 2 ..., -1 = 빈칸)
```

타일 (0, 0)의 왼쪽 위 모서리가 Tilemap 물체의 위치이고, 열은 +X, 행은 -Y로 늘어납니다.
### 미리 만든 동작 (Inspector > Behaviour)

물체를 고르고 Inspector의 **Behaviour** 목록에서 고르면 예시 스크립트가 `Scripts/`에 복사되어 바로 붙습니다. 값은 Script values에서 조절하고, 스크립트는 프로젝트 것이므로 VS Code에서 마음대로 고쳐도 됩니다 (같은 이름 파일이 이미 있으면 덮어쓰지 않고 그 파일을 붙입니다).

| 물체 | Behaviour | 하는 일 |
|---|---|---|
| Camera | View only | 스크립트 없음, 놓인 자리에서 보기만 |
| Camera | Free-fly camera (`FreeFlyCamera.rb`) | WASD 이동, Q / E 내려가기 / 올라가기, 오른쪽 마우스로 둘러보기, Shift 빠르게 |
| Camera | Walking camera (`WalkingCamera.rb`) | 1인칭 걷기: 중력, 바닥과 벽에 막힘 (`physics.cast`), Space 점프, Shift 달리기 |
| 모델 | Spin / Float / Physics prop | 제자리 회전 / 위아래로 떠다니기 / 떨어지고 굴러가는 물리 물체 |
| 조명 | Flicker / Pulse | 불안정하게 깜빡임 / 부드럽게 밝아졌다 어두워짐 |

### 전투, 아이템, 퀘스트

`gameplay`는 자주 만드는 규칙을 모아 둔 기능입니다. 쓰지 않고 직접 만들어도 됩니다.

```ruby
def start
  player = find('Player').id
  enemy  = find('Enemy').id
  gameplay.vitals(player, health: 100, faction: 'player')
  gameplay.vitals(enemy, health: 50, faction: 'enemy') { |id, _| skeletal.ragdoll(id) }
  gameplay.enemy(enemy, target: player, vision: 10)
  gameplay.quest('hunt', objectives: { 'kill:enemy' => 1 }, reward: -> { gameplay.give('token') })
end
```

공격은 `gameplay.attack(id, damage: 25)`, 대화는 `gameplay.dialogue`와 `gameplay.talk`, 체크포인트는 `gameplay.checkpoint`와 `gameplay.restore_checkpoint`입니다.

### 저장

`state`에 넣은 값은 장면이 바뀌어도 유지되고, `state.save`를 불러야 디스크에 저장됩니다. Run을 시작하면 기본 슬롯을 자동으로 읽습니다.

```ruby
def start
  state['score'] ||= 0                                   # 저장이 없을 때만 0
  entity.position = state['pos'] if state['pos']
end

def update(dt)
  if input.pressed?(:f2)
    state['pos'] = entity.position
    state.save                                           # state.save('slot2') 처럼 슬롯 지정 가능
  end
end
```

저장되는 것은 `state`에 넣은 숫자, 글자, 배열, 해시뿐입니다. **물체 상태는 자동으로 저장되지 않으므로** 복원할 값을 직접 넣고 `start`에서 적용하세요. `gameplay`의 아이템, 퀘스트, 체크포인트는 `state`에 함께 들어갑니다.

### 화면 UI

화면은 항상 1280×720 기준이고 창 크기에 맞춰 늘어납니다. `rect`는 `[x, y, 너비, 높이]`입니다. 만들기 호출은 같은 id로 다시 부르면 갱신되므로 `update`에서 매번 불러도 됩니다.

```ruby
def update(dt)
  ui.label('score', "점수 #{state['score']}", rect: [20, 20, 200, 40])
  ui.button('save', '저장', rect: [20, 70, 120, 40])
  state.save if ui.clicked?('save')
end
```

`ui.panel`, `ui.progress`, `ui.image`, `ui.text_input`, `ui.scroll_list`, 자동 배치 `ui.stack` / `ui.grid`도 있습니다.

**Run 없이 배치 보기:** 에디터에서 **View → Game UI preview** (Ctrl+U)를 켜면 편집 화면 위에 UI가 그려집니다. 스크립트를 저장할 때마다 다시 그려집니다.

- 미리보기 중에도 스크립트의 `start` / `update`는 장면 **복사본**에서 실행됩니다. 그래서 원래 장면은 바뀌지 않습니다.
- 물리·소리·장면 이동·네트워크 명령은 무시됩니다.
- `state.save`는 임시 폴더에 저장되고, 키 입력과 클릭은 들어오지 않습니다.
- 에러가 나면 Console에 나오고 미리보기가 멈춥니다. 고쳐서 저장하면 다시 시작합니다.

### 소리

```ruby
def start
  audio.music('Assets/Audio/theme.ogg', volume: 0.5)
  @engine = audio.play('Assets/Audio/motor.wav', loop: true, position: entity.world_position)
end

def update(dt)
  audio.update(@engine, position: entity.world_position)   # 소리 위치를 물체에 맞춤
end
```

### 애니메이션과 컷신

```ruby
def start
  skeletal.play(entity.id, 'Idle')                # 모델에 들어 있는 뼈 애니메이션 클립
  sequencer.define('intro', duration: 4) do |s|   # 카메라, 자막, 페이드를 묶은 컷신
    s.camera(0..4, eye: [[0, 2, -8], [4, 3, -6]], target: [0, 1, 0], ease: :in_out)
    s.fade(0..1, from: 1, to: 0)
  end
  sequencer.play('intro')
  fx.play(:sparks, position: [0, 1, 0])          # 파티클 + 섬광 + 흔들림 묶음 (:explosion, :blood_hit, :magic, :splash)
end

# 시퀀스의 s.signal(2, 'door') 시각에 불림
def on_cue(name)
  camera.shake(0.2) if name == 'door'
end
```

### 물체 만들기, 장면 전환

```ruby
def update(dt)
  @bullet = scene.spawn('Assets/Bullet.e999prefab', position: entity.world_position) if input.pressed?(:f2)
  scene.load('Second.e999project') if input.pressed?(:f3)
end
```

장면을 바꾸면 스크립트가 처음부터 다시 시작합니다. 이어 가야 할 값은 `state`에 넣으세요.

### C++ 네이티브 모듈 (이 게임 전용 엔진 최적화)

게임은 Ruby로 만듭니다. C++ 모듈은 **최적화 전용**입니다. Ruby로는 해결할 수 없는 엔진 쪽 문제가 이 게임에서만 생길 때 씁니다. 예를 들면 이런 경우입니다.

- 이 맵에는 캐릭터가 너무 많아서, 멀리 있는 캐릭터까지 매 프레임 애니메이션을 돌릴 수 없다
- 이 레벨에만 맞는 컬링 규칙이 필요하다 (벽 너머 구역은 그리지 않기 등)
- GPU 시간을 보고 이 게임에 맞게 엔진 설정을 바꾸고 싶다

C++ 모듈은 물체를 옮기거나 게임 규칙을 실행하지 않습니다. 프레임 정보(카메라, 물체 위치, CPU·GPU 시간)를 읽고, 최적화 결정만 내립니다.

- `set_hidden`: 그리기에서 빼기 (렌더링, 레이트레이싱, 그림자). Ruby에서는 그대로 보이고 움직일 수 있습니다.
- `set_animation_interval`: 캐릭터 애니메이션을 N프레임마다 갱신
- `set_graphics`: 엔진 설정 바꾸기 (`Engine.rb`와 같은 키: `"lod"`, `"rt_mega_geometry_error"`, `"rt_bounces"` 등)

사용법: 프로젝트 폴더에 `Native` 폴더를 만들고 `.cpp`를 넣습니다. Run을 누르면 엔진이 설치된 Visual Studio("C++를 사용한 데스크톱 개발")로 `Native/bin/Game.dll`을 만들어 매 프레임 Ruby 다음에 실행합니다. 소스가 바뀐 경우에만 다시 빌드하고, 컴파일 오류는 출력 창에 나옵니다(전체 로그: `Native/bin/obj/build.log`). 게임을 내보내면 DLL만 들어가고 소스는 들어가지 않습니다. API는 엔진 폴더의 `Sdk/include/Engine999/Game.h`에 있습니다.

멀리 있는 캐릭터의 애니메이션을 줄이는 예:

```cpp
// Native/Game.cpp
#include <Engine999/Game.h>
static void Update(const E999Api* api, double dt) {
  E999FrameStats frame;
  api->frame_stats(api->context, &frame);
  for (uint32_t i = 0; i < api->object_count(api->context); ++i) {
    uint64_t id = api->object_id(api->context, i);
    float p[3];
    if (!api->is_character(api->context, id) || !api->world_position(api->context, id, p)) continue;
    float dx = p[0] - frame.camera_position[0], dz = p[2] - frame.camera_position[2];
    float distance2 = dx * dx + dz * dz;
    api->set_animation_interval(api->context, id, distance2 > 80.f * 80.f ? 4 : distance2 > 30.f * 30.f ? 2 : 1);
    api->set_hidden(api->context, id, distance2 > 400.f * 400.f);   // 400 m 밖은 그리지 않음
  }
}
E999_GAME_MODULE_EXPORT const E999GameModule* E999GetGameModule(uint32_t version) {
  static E999GameModule module{E999_GAME_API_VERSION, sizeof(E999GameModule), nullptr, Update, nullptr};
  return version == E999_GAME_API_VERSION ? &module : nullptr;
}
```

C++ 코드는 엔진과 같은 프로세스에서 돌기 때문에, 잘못된 포인터 접근은 게임 전체를 멈춥니다. 무엇이 느린지는 `frame_stats`의 GPU 시간(`graphics.gpu_profiling = true`)이나 `E999_FRAME_PROFILE=1` 출력으로 먼저 확인하고, 그 부분만 C++로 다루세요.
## 6. 문제가 생겼을 때

| 증상 | 확인할 것 |
|---|---|
| 오류 위치를 모르겠음 | Issues 패널의 항목을 더블클릭하면 VS Code가 해당 줄을 엶 |
| 오류 뜻을 모르겠음 | 스크립트 오류에는 `at 파일:줄`, `Did you mean: ...?`(비슷한 이름), `Hint: ...`(흔한 원인)가 붙음. Issues 항목에 마우스를 올리면 전체가 보임 |
| `undefined method ... for nil` | `find`가 nil을 돌려줌. 물체 이름 오타이거나, `Engine.rb`에서 `entity`를 씀 (`entity`는 객체 스크립트 전용) |
| `Unknown input key` | 오류 메시지에 쓸 수 있는 키 목록이 나옴 |
| `Unknown raster graphics property` | 옵션 이름 오타. `Engine.rb` 기본 템플릿과 비교 |
| API 이름이 기억나지 않음 | VS Code에서 `ui.`처럼 서비스 이름 뒤에 점을 찍으면 Engine999 extension이 메서드와 인수를 보여 줌 |
| 값을 눈으로 보고 싶음 | `debug.watch('이름', 값)`은 Runtime inspection에, `puts`는 Console에 표시 |
| 줄 단위로 따라가고 싶음 | VS Code에서 F9로 중단점, F5로 실행, F10으로 한 줄씩 (`EditorUserGuide.md` 12장) |
| 캐릭터가 바닥을 통과 | 바닥에 Static 물리 지정 |
| 스크립트가 실행되지 않음 | Inspector에서 Script를 연결했는지, Run 중인지 확인 |
| 물체가 스크립트대로 안 움직임 | `:dynamic`이면 물리가 위치를 정함 (5장 "이동과 물리") |
| 그래픽 값이 미리보기에 안 보임 | `configure_graphics`에 값을 직접 썼는지, 렌더러에 맞는 그룹(`raster` / `rt`)인지 확인 |

AI 도우미(Claude Code, Codex, Copilot)를 쓴다면 새 프로젝트에 들어 있는 `AGENTS.md`(AI 스킬북)가 이 문서의 규칙을 AI에게 알려 줍니다. 예전 프로젝트에는 에디터의 **Project → Add AI skill book**으로 넣습니다.

## 7. 참고 문서

| 문서 | 내용 |
|---|---|
| `EditorUserGuide.md` | 에디터 전체 사용법 |
| `GameSystems.md` | 저장, 소리, 파티클, 연기와 불, 지형, 길찾기, 컷신, 네트워크, UI, 게임패드, 애니메이션, 물리의 세부 옵션과 범위 |
| `Gameplay.md` | 전투, 적, 대화, 퀘스트, 캐릭터 고도화 |
| `SkeletalAnimation.md` | 뼈 애니메이션, IK, 래그돌 |
| `Exporting.md` | 게임 내보내기 |
