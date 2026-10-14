# Engine 999 V3

처음 사용하는 분은 [에디터 전체 사용 설명서](Docs/EditorUserGuide.md)를 참고하세요. 프로젝트 만들기·장면/에셋 편집·스크립트·그래픽·애니메이션·오류 추적·게임 배포를 설명합니다.

`out/build/x64-Release/bin/Editor.exe`를 실행하면 Qt 기반 프로젝트 미리보기 창이 열립니다. 코드는 내부 파일 탭 또는 VS Code에서 작성하고, Run으로 같은 뷰포트에서 정식 엔진을 가동합니다. SSAO 등 그래픽 설정은 프로젝트의 `Scripts/Engine.rb`에서 제어합니다.

[게임 EXE / 에디터 배포](Docs/Exporting.md) · [PhysX 물리](Docs/Physics.md) · [Qt UI 꾸미기](Docs/QtEditor.md) · [Studio 사용법](Docs/Studio.md) · [프로젝트 현황](Docs/ProjectStatus.md) · [그래픽 제어 모드](Docs/Editor.md) · [독립 RT](Docs/DXR.md)

구형 Win32 에디터는 CMake의 `E999_EDITOR_QT=OFF`로 빌드할 수 있습니다. 친구에게 전달할 때 실행 파일과 Assets / Shaders / Runtime 폴더, 프로젝트 파일과 Scripts 폴더를 함께 전달하세요.
