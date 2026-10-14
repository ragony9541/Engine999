# 게임플레이 공통 기능

File → **New advanced gameplay test project...**를 선택하고 빈 폴더에 저장한다. 예제는 이동, 카메라, 전투, 적, 대화, 아이템, 퀘스트와 체크포인트를 묶은 작은 시험 장면이다. 실제 게임의 규칙과 입력은 프로젝트의 `Scripts`에서 바꾼다. 엔진에 전역 게임 단축키를 추가하지 않았다.

예제 조작: WASD 이동, Shift 달리기, Space 점프, 오른쪽 마우스를 누르고 움직여 카메라 회전, 왼쪽 마우스 근접 공격, Q 회피, E 상호작용, R 체크포인트 복귀. 초록 수정과 적을 처리하면 퀘스트 보상이 한 번 지급된다. 안내 오브젝트에서 대화와 저장을 시험할 수 있다. Stop하면 원래 편집 장면으로 돌아온다.

## 이동과 카메라

```ruby
def start
  @controller=character(speed:3,jump:5).camera_relative(camera)
  camera.orbit(entity.id,input:input,distance:4.5,height:0.55)
end
def update(dt)
  @controller.update(dt)
  entity.rotation[1]=@controller.heading if @controller.moving
end
```

이동에는 가속/감속, 대각선 속도 정규화, 0.1초 coyote time, 0.12초 jump buffer가 적용된다. 실제 점프의 마지막 판단은 GPU 물리의 접지 검사다. `@controller.dodge(speed:10,duration:0.18)`은 이동 가속을 잠시 우회한다. 스태미나 소비와 무적 여부는 게임 규칙으로 연결한다. `camera.follow`도 유지하며 orbit은 마우스 입력·높이·거리·회전 감도·추종 속도를 설정한다. 기존 카메라 물리 sweep으로 벽 관통을 막는다.

## 전투와 적

```ruby
gameplay.vitals(entity.id,health:100,stamina:100,faction:'player') { |id,source| skeletal.ragdoll(id) }
gameplay.attack(entity.id,damage:25,range:2.2,radius:0.3,cooldown:0.4,cost:12)
# 직선 총기 판정도 같은 API를 이용한다. 이펙트/발사 애니메이션은 스크립트로 붙인다.
gameplay.attack(entity.id,direction:[0,0,1],damage:20,range:100,radius:0,cost:0)
gameplay.invulnerable(entity.id,0.2)
gameplay.enemy(enemy_id,target:player_id,patrol:[[3,0.92,3],[5,0.92,5]],vision:10)
```

공격은 실제 PhysX ray/sphere sweep의 가장 가까운 충돌체를 조회한다. 벽 또는 다른 물체가 가리면 뒤의 적을 맞히지 않는다. 같은 faction에는 피해를 주지 않는다. 체력·스태미나·재생·쿨다운·피격 유예·사망 콜백을 제공한다. 적은 순찰/추적/공격/대기 상태, 실제 시야 ray, 잠깐의 추적 기억을 사용한다. 현재 NavMesh 경로 탐색이나 복잡한 전술 AI는 없다. 적 제어기는 최대 64개, 시야 조회는 틱당 24개로 분산한다.

물리 조회는 비동기다. `hit=physics.cast(origin,direction,distance:10,radius:0,ignore:entity.id)` 다음 틱부터 `hit.ready?`를 확인한다. `hit.id`는 충돌한 루트 객체 ID이며 미충돌 시 nil, `hit.distance/position/normal`도 제공한다. 동시 대기 조회는 128개다.

## 상호작용·대화·진행 저장

```ruby
gameplay.interactable(item_id,label:'Collect',once:true) { |player,item| gameplay.give('crystal');scene.destroy(item) }
gameplay.interact(player_id)
gameplay.quest('intro',objectives:{'item:crystal'=>1,'kill:enemy'=>1},reward:-> { gameplay.give('token') })
gameplay.checkpoint(player_id,'courtyard')
gameplay.restore_checkpoint(player_id)
```

상호작용은 거리와 장애물 검사를 한다. 대화는 `gameplay.dialogue(name,nodes:{'start'=>{text:'...',choices:[{text:'...',next:'other',action:-> { ... }}]}})`로 정의하고 `gameplay.talk(name)`으로 표시한다. 선택지는 노드당 최대 8개다. 대화 중 공격과 상호작용을 막고, 이동 정지는 예제 Player에서 처리한다.

`give/take/item_count`, `quest_progress/quest_complete?`, `emit(event,count)`를 제공한다. 인벤토리·퀘스트 진도·지급 여부·체크포인트는 `state['gameplay']`에 들어간다. 체크포인트는 기존 저장 서비스를 이용해 디스크에 저장한다. 평소 아이템 변화는 메모리에 반영되므로 원하는 시점에 `state.save`를 호출한다. 실행 중 `state.load`나 `state.restore`를 직접 호출하면 이어서 `gameplay.restore_state`로 공통 서비스도 갱신한다. 장면 전환에 따른 내부 상태 복원은 자동이다.

## 캐릭터 고도화

모델 포맷 E999 v4는 primitive당 표정 12개를 지원한다. 기존 v1/v2/v3 모델도 읽는다. 이미 가져온 v3 모델을 다시 변환할 필요는 없으며, 추가 표정이 필요한 GLB만 다시 가져온다. 최신 v4 모델에는 최신 Engine/Editor가 필요하다.

```ruby
voice=audio.play('Assets/Audio/voice.wav')
skeletal.lips_from_audio(entity.id,voice,morph:'MouthOpen',gain:3)
skeletal.visemes(entity.id,voice,cues:[[0,{'MouthWide'=>0}],[0.1,{'MouthWide'=>0.8}],[0.25,{'MouthWide'=>0}]])
skeletal.joint_limit(entity.id,'Knee_L',twist:[-1.7,0.1],swing:[0.2,0.2]) # 라디안
skeletal.knockdown(entity.id,seconds:2,clip:'Idle')
skeletal.recover(entity.id,clip:'GetUp',fade:0.6) # 모델에 이 클립이 있을 때
```

음원 기반 입 움직임은 10ms 구간 RMS와 부드러운 attack/release를 사용한다. 음소 자동 인식은 아니다. 정확한 발음은 음원 시간에 맞춘 viseme cue와 실제 얼굴 shape key가 필요하다. pause와 음원 종료를 반영한다. 관절 한도는 bone 이름별 twist 범위와 두 swing 각도를 설정한다. twist는 관절 프레임의 X축이고 swing은 나머지 두 축이다. 예제 값은 시험 마네킹 기준이므로 실제 rig의 축과 운동 범위에 맞춰 바꾼다. `bone_impulse(id,bone,[x,y,z])`는 실제 시뮬레이션 중인 뼈에 충격을 준다.

자동 복귀는 물리로 이동한 골반 근처에서 바닥을 찾고, 원래 character capsule이 다른 물체와 겹치지 않는지 검사한다. 공간이 없으면 래그돌을 유지하며 다시 시도한다. 복귀 위치로 capsule과 시각 pose를 함께 옮긴다. 기본 Idle 복귀는 물리 pose에서 서 있는 pose로 블렌딩하는 시험용 처리다. 자연스러운 일어서기는 아티스트가 만든 GetUp 클립을 연결해야 한다. `ragdoll_active?`는 네이티브 복귀 결과를 확인하는 API다.

## 머리카락

요청한 참고 대상은 다이애나의 외형이 아니라 최적화 기법이다. [Capcom GDC 2026 공식 발표](https://image.docswell.com/s/CAPCOM_RandD/5DM2NL-gdc2026-implementing-real-time-path-tracing-in-re-engine) 43~46쪽에서는 하드웨어·소프트웨어 래스터라이저를 함께 사용하는 strand 렌더링, RT용 fallback mesh, PRAGMATA의 그림자 불일치에 대응하는 strand BVH 및 BVH용 subdivision 생략을 설명한다. 9쪽에서는 skinning·cloth 계산을 공통 compute pass에서 재사용한다. 해당 파이프라인은 현재 엔진에 구현되지 않았다.

현재 적용한 자체 최적화: GPU PhysX 머리/옷 체인 및 래그돌의 뼈 선택·메시 가중치 검사를 rig 생성 또는 설정 변경 시에만 수행한다. 기존 rig를 사용하는 프레임에서는 전체 메시 정점을 다시 순회하지 않는다. 체인·관절 제한·질량·asset·world scale 변경은 기존 signature로 감지하여 재생성한다. 매 프레임 anchor 갱신과 물리 readback 보간은 유지한다. 이것은 현재 카드/뼈 방식의 자체 최적화이며 Capcom strand 기법 구현으로 분류하지 않는다. 프레임 향상 수치는 측정하지 않았다.

실제 strand 렌더러의 공통 변형 결과 재사용, 가닥용 래스터라이저 및 독립 RT BVH는 후속 작업이다.

새 시험 모델은 독자 제작한 36개 머리 카드, 가닥 alpha mask, 짧은 앞머리와 긴 뒷머리를 사용한다. strand 방향의 두 반사 lobe와 색을 유지하는 내부 산란·뒤쪽 빛 투과를 적용했다. 기존 거칠기 필터·alpha mip coverage·현재/이전 bone 및 morph motion을 사용한다. Blender에서 실제 머리 카드/UV/마스크/뼈를 만들어 가져오면 같은 재질을 쓸 수 있다.

현재 머리/옷 움직임은 GPU PhysX 뼈 체인과 몸통 충돌체 기반이다. 수만 가닥 개별 strand solver나 정점 단위 cloth 시뮬레이션은 구현된 기능이 아니다. 시험용 블록 마네킹은 동작 검사용이며 최종 인체·얼굴·머리 에셋의 품질을 대신하지 않는다. 독립 DXR과 대형 맵 작업은 별도다.
