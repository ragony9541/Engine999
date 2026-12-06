# 장면 편집과 에셋 관리

## 모델 가져오기부터 실행까지

1. 프로젝트를 저장한 뒤 Assets 탭 Import 탭으로 정적 `.glb` 또는 `.E999` 모델을 가져온다. PNG/JPG/JPEG/BMP 텍스처도 가져올 수 있다. 원본을 덮어쓰지 않고 프로젝트의 `Assets`에 복사하며 모델의 텍스처 의존성도 함께 보관한다.
2. 모델을 선택하고 3D Preview로 확인한다. Scene 메뉴의 Return to scene으로 프로젝트 장면으로 돌아간다. 에셋 미리보기는 프로젝트를 변경하지 않는다.
3. Scene objects의 Editable scene으로 편집 장면을 만든다. 기존 갤러리는 Undo로 복원할 수 있다. Assets의 Place로 모델을 배치한다.
4. 목록 또는 뷰포트에서 물체를 선택하고 Inspector에서 이름, 위치, 회전, 크기를 수정한다. 회전 입력은 도 단위다. Focus는 선택한 모델에 카메라를 맞춘다. 현재 선택 검사는 모델 경계 상자 기준이며, 기즈모·스냅·그룹 편집은 [SceneTransforms.md](SceneTransforms.md)를 참고한다.
5. 가져온 모델의 원래 재질을 기본으로 유지한다. Override material을 켜면 색·거칠기·금속성을 바꿀 수 있다. Albedo/Normal/Roughness/Metallic 텍스처는 Inspector 또는 Assets의 할당 버튼으로 지정한다.
6. 필요하면 Ruby 스크립트와 GPU 물리 body를 지정한다. 모델 충돌체는 모델 전체의 경계 상자이며 정밀 삼각형 충돌체가 아니다.
7. 프로젝트를 저장하고 Run한다. 실행 중 장면·에셋 편집은 잠기며 Stop하면 실행 전 편집 장면으로 돌아온다.

## 편집과 파일 관리

Duplicate/Delete와 Undo/Redo를 제공한다. 입력 칸에 커서가 있으면 Undo/Redo는 그 칸에 적용하고, 그 밖에는 장면 변경에 적용한다. 형상 생성 버튼은 추가하지 않았다.

에셋 필터, 이미지 미리보기, 모델 정보, Refresh를 제공한다. 외부에서 에셋 파일을 바꾼 뒤 Refresh하면 다시 읽는다. Rename은 현재 장면과 Undo/Redo 기록의 참조도 갱신한다. 장면 또는 편집 기록에서 사용하는 파일과 모델의 텍스처 의존 파일은 삭제할 수 없다. 삭제 가능한 파일은 확인 후 휴지통으로 보낸다. 파일 이름 변경과 파일 가져오기 자체는 장면 Undo의 대상이 아니다.

Save As는 Scripts와 Assets를 함께 복사한다. 게임 한 파일 내보내기에도 프로젝트 모델과 텍스처가 포함되며 누락된 에셋은 실행/내보내기 전에 오류로 안내한다. 저장 편의성은 [EditorSaving.md](EditorSaving.md), 배포는 [Exporting.md](Exporting.md)를 참고한다.

프로젝트 형식은 E999STUDIO 8이며 기존 1~7 형식도 읽는다. 장면 최대 256개 오브젝트, 렌더링 최대 512개 모델 파트를 지원한다. GLB 스켈레탈/표정/클립 가져오기와 기본 애니메이션 편집은 SkeletalAnimation.md 및 ProductionTools.md를 참조한다. FBX는 지원하지 않는다.

## UI 수정 위치

도킹 패널과 메뉴는 `Editor/qt/StudioWindow.ui`, 장면 목록·Inspector·Assets 내부 위젯은 `Editor/qt/scene/SceneTools.cpp`, 스타일은 `Assets/Editor/Theme.qss`에 있다. 에셋 처리 코드는 `Editor/qt/assets/AssetService.cpp`이다.

조명과 시작 카메라 편집은 [SceneLightingCamera.md](SceneLightingCamera.md)를 참고한다.

모델 재가져오기는 Assets → Source... / Reimport를 사용한다. 배치·ID·연결을 유지하며 갱신한다. 상세 내용은 [ProductionTools.md](ProductionTools.md)를 참조한다.
