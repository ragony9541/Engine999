# 애니메이션 제작 · 모델 갱신 · 성능 분석

View 메뉴에서 **Animation authoring**, **Performance analysis** 패널을 연다. 패널은 기존 Qt 도킹 방식으로 이동하거나 독립 창으로 띄울 수 있다.

## 애니메이션 제작

1. Scene objects에서 스켈레탈 모델을 선택하고 Load selected character를 누른다.
2. Clip / Track으로 편집 대상을 고른다. 시간 슬라이더와 Time은 초 단위다.
3. New / duplicate clip으로 클립을 만들거나 복제한다. Add key / new track으로 선택한 뼈의 위치·회전·크기 또는 morph 트랙의 키를 만든다.
4. 키 표의 Time과 값을 수정한 뒤 Apply key edits를 누른다. 위치·크기는 XYZ, 회전은 정규화된 quaternion XYZW, morph는 최대 12개 가중치다. 사용하지 않는 값은 0을 유지한다. 표정 채널의 bone은 해당 mesh의 morphNode에 대응하는 뼈/노드를 고른다. 키 삭제 후에도 Apply가 필요하다.
5. Preview draft at time은 해당 시점, Play draft clip은 연속 재생을 보여준다. 미리보기 모델과 텍스처는 프로젝트 밖 임시 폴더에 있으며 장면 배치와 원본 모델을 바꾸지 않는다. Undo draft / Redo draft는 클립 편집을 되돌린다.
6. Speed / Transition fade / Loop / Blend clip / Blend weight / Blend subtree와 이벤트 시간·이름을 설정한다. Keep clip transition / events로 현재 클립 설정을 보관한다.
7. Save animation into model은 E999 모델의 클립을 저장한다. `.previous` 이전 모델과 `.motion.json` 제작 설정을 함께 보관한다. 외부에서 모델이 바뀌었다면 덮어쓰지 않고 다시 불러오도록 안내한다. 삭제한 클립을 사용하는 게임 스크립트는 직접 수정한다.
8. Generate runtime Ruby script는 선택한 클립·블렌드·전환 시간·이벤트를 실행하는 Ruby 파일을 만든다. Inspector에서 캐릭터에 연결한다. 기존 이동/전투 스크립트를 교체하고 싶지 않다면 생성된 `start` 내용을 기존 스크립트에 합친다. 이벤트 기본 동작은 Runtime inspection의 animation_event 표시이며 실제 발소리·타격 처리 등은 해당 콜백에 작성한다.

Save all과 실행 전 저장에도 애니메이션 초안이 포함된다. 적용 전 키 표가 남아 있으면 Apply 후 저장하도록 안내한다. Run/내보내기 중에는 제작 파일 수정을 막는다. 종료·프로젝트 전환 시 미저장 애니메이션도 확인한다. 30초마다 `.editor/animation-drafts`에 모델 초안과 적용 전 키 표를 기록하며 같은 원본 모델을 다시 불러오면 복구를 제안한다. 원본이 외부에서 바뀐 경우 자동 복구를 적용하지 않는다. 저장/명시적 버리기 후 초안을 제거한다.

이 도구는 기존 리그의 기본 키프레임·클립·블렌드·이벤트 제작 도구다. 인체 모델링·스키닝·리깅과 복잡한 모션 제작은 Blender에서 한다. Bezier 곡선·모션 캡처 정리·상태 그래프 제작기는 아직 제공하지 않는다. 엔진의 128 bones / 128 clips / 클립당 384 tracks / track당 10,000 keys / 12 morph 제약을 따른다.

## Blender 수정 후 갱신

Assets에서 기존 E999 모델을 고르고 **Source...**로 Blender에서 내보낸 GLB를 연결한다. **Reimport**를 누르면 같은 GLB를 다시 변환한다. 경로가 없거나 사라졌으면 파일을 고르는 창을 연다. `.blend`는 직접 읽지 않으므로 Blender에서 GLB를 다시 내보내야 한다. 원본 연결은 해당 PC의 Editor 설정에 기억하며 프로젝트를 다른 PC로 옮긴 경우 다시 연결한다.

현재 클립을 유지할지 선택한다. 유지하면 Editor에서 만든 클립을 포함한 기존 이름의 클립을 보존한다. Blender에서 모션도 수정했으면 **No**로 원본 클립을 사용한다. 뼈 이름/개수/부모 구조가 달라진 경우 기존 클립 유지 옵션을 거부한다.

새 모델·텍스처를 준비한 뒤 기존 **모델 경로를 원자적으로 교체**한다. 장면 ID·위치·회전·크기·스크립트·프리팹 참조는 유지한다. 장면을 보고 있었다면 그 장면에서 갱신하며, 에셋 미리보기 중이었다면 미리보기도 갱신한다. 이전 모델은 `.previous`로 남기며 이전 텍스처 폴더도 보존한다. 반복 갱신으로 보존된 텍스처 폴더가 늘어날 수 있으므로 현재/이전 모델의 참조를 확인한 뒤 정리한다. Run 중에는 교체하지 않는다. 자동 감시 변환이 아니라 명시적 Reimport 방식이다.

## 성능 분석

Run에서 패널을 열고 Record를 켠다. 미리보기의 30FPS 제한과 구분하며 초기 30프레임과 Pause 프레임은 측정에서 제외한다. 최근 최대 1,800프레임을 보관한다.

- 평균 FPS / 평균 프레임 ms, 프레임 시간 그래프, 하위 1% FPS를 표시한다. 1%는 느린 1% 프레임 시간의 평균을 FPS로 환산한다. 최소 100개 샘플부터 표시한다.
- 래스터 GPU: CSM, local shadows, motion, AO, opaque, SSR, glass, fog, TAA, exposure, bloom, tone map의 시간과 비중을 표시한다.
- 독립 RT: 현재 노출된 전체 GPU 시간만 표시하며 래스터 패스 항목은 N/A다.
- Capture baseline으로 현재 GPU 패스 평균을 기록하고 이후 차이를 비교한다. 해상도/렌더러/Run 상태가 바뀌면 표본·기준을 초기화한다.
- Export CSV로 프레임별 원본 시간을 저장한다. GPU 타임스탬프는 완료된 프레임의 결과라 표시 프레임과 지연될 수 있다. CPU·GPU 시간을 더하지 않는다.

실제 프레임 시간에는 Editor·스크립트·Present 등의 비용이 포함된다. 이 창의 값만으로 단독 게임 성능이나 다른 PC의 240FPS를 보장하지 않는다. 패널을 닫거나 기록을 끄면 이 도구가 활성화한 GPU profiling을 해제한다. 스크립트에서 별도로 켠 profiling 설정은 유지한다. 타임스탬프 수집 자체에 소량의 비용이 있다.

게임 EXE에는 Editor/Qt·애니메이션 자동 복구·모델 이전 저장본·제작 설정이 포함되지 않는다. 실제 저장한 E999 클립과 생성/연결한 Ruby는 포함된다.
