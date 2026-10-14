# 프로젝트 개발과 배포

2026-10-10 물리 후속: 물리는 NVIDIA CUDA GPU 우선이며 GPU 미지원/초기화 실패 시 CPU PhysX로 자동 대체한다. 아래 GPU 필수/CPU 자동 전환 없음은 초기 배포 기록이다. DLSS·독립 RT의 하드웨어 요구는 그대로이며, CPU 물리 대체가 해당 렌더 기능 지원을 대신하지 않는다.

## 개발 시작

Release Editor.exe를 열면 프로젝트 선택 창이 먼저 표시된다. 최근 프로젝트를 선택하거나 `.e999project`를 연다. 새 프로젝트는 빈 폴더에 만든다. 임시 그래픽 테스트도 가능하지만 실제 개발을 계속하려면 Save all로 영구 폴더에 저장한다.

프로젝트 파일 또는 프로젝트 파일이 하나 들어 있는 폴더를 에디터에 끌어 놓아도 열린다. Project → Open project folder로 탐색기를 열고, 외부에서 프로젝트 메타데이터를 변경했다면 Reload project from disk를 사용한다. 잘못된 프로젝트를 선택하면 현재 프로젝트를 유지한다. 다시 열면 이전에 열었던 프로젝트 내부 파일 탭이 복원된다.

Scripts에는 Ruby 코드, Assets에는 프로젝트 리소스를 둔다. Save all은 열린 파일과 프로젝트를 저장한다. Ctrl+S는 현재 파일, Ctrl+Shift+S는 전체 저장이다. 저장 충돌 방지·이전 저장 백업·30초 간격 미저장 텍스트 복구는 [EditorSaving.md](EditorSaving.md)를 참조한다. 복구용 자동 스냅샷은 실제 파일을 자동 저장하는 기능과 다르다.

## 친구와 함께 개발하기: 에디터 ZIP

Project → Export editor development kit에서 `EngineStudio.zip`을 만든다. 친구는 ZIP을 풀고 EngineStudio/Editor.exe를 실행한다. Qt, Ruby, 엔진, 셰이더, 샘플, 필요한 Visual C++ DLL과 문서가 포함된다. Visual Studio, Qt SDK, PhysX SDK 설치는 필요하지 않다. 원본 C++ 소스와 빌드 캐시는 포함하지 않는다.

현재 프로젝트는 에디터 ZIP에 포함하지 않는다. 프로젝트 폴더를 별도로 공유하고 그 안의 `.e999project`를 연다. 프로젝트 폴더에서 Scripts와 Assets를 함께 전달해야 한다. Windows ZIP 압축의 개별 파일 2 GiB 제한 때문에 이를 넘는 개발용 파일이 있다면 GameExporter의 폴더 내보내기를 사용한다.

## 플레이만 시키기: 게임 EXE 하나

1. 플레이를 멈추고 프로젝트를 저장한다.
2. Project → Export game as one EXE를 선택한다.
3. 프로젝트 폴더 바깥에 `MyGame.exe`를 저장한다.
4. 친구에게 그 EXE 하나를 전달한다. 더블 클릭하면 게임이 실행된다.

엔진, 프로젝트 메타데이터, Scripts/Assets, 기본 엔진 리소스, Ruby 전체 런타임, 셰이더, PhysXGpu.dll 및 필수 Visual C++ DLL을 압축해 EXE에 넣는다. Editor.exe, Qt DLL, 에디터 테마, 테스트 프로그램, C++ 소스와 SDK는 게임에 포함하지 않는다. 직접 추가한 네이티브 플러그인과 별도 외부 Ruby gem의 의존성까지 자동 분석하는 기능은 아직 없다. 런타임 폴더에 기본으로 번들된 Ruby 라이브러리만 포함한다.

첫 실행은 `%TEMP%/Engine999/Games/<패키지 SHA256>`에 파일을 자동 추출하고 Engine.exe를 숨겨진 콘솔로 실행한다. 게임 창은 정상적으로 표시된다. 다음 실행은 기존 파일의 체크섬을 확인해 재사용한다. 일부 파일이 손상되면 해당 파일을 복구한다. 캐시가 청소되면 다시 추출한다. 플레이어가 따로 DLL을 배치하거나 Ruby를 설치할 필요는 없다.

이는 **배포 파일 하나**를 만드는 기능이며 모든 DLL과 Ruby를 메모리에서 직접 실행하는 방식은 아니다. 디스크에는 압축 해제 공간이 필요하다. 게임이 오류로 종료되면 캐시 폴더의 Game.log 경로를 알림으로 표시한다. 캐시 안의 Project/Assets/Scripts를 영구 세이브 데이터 위치로 사용하지 않는다. 별도 게임 세이브 API는 아직 없다.

게임 EXE는 Windows x64용이다. PhysX 강체를 사용하는 게임은 래스터 모드에서도 NVIDIA CUDA GPU와 호환 드라이버가 필요하며 GPU 초기화 실패 시 CPU 물리로 전환하지 않는다. Windows 10/11 시스템 라이브러리와 GPU 드라이버는 묶지 않는다. RT를 선택한 프로젝트는 DXR 지원 GPU가 필요하므로 친구용 게임은 Scripts/Engine.rb의 renderer를 `:raster`로 설정한다. 내보내기는 렌더러 설정을 임의로 바꾸지 않는다. 하드웨어별 FPS는 별도 확인해야 한다.

원본 프로젝트는 남으며 내보낸 게임에서 수정한 내용이 에디터로 돌아오지 않는다. 게임을 갱신할 때는 다시 내보낸 EXE를 전달한다. 서명·설치 프로그램·자동 업데이트·스크립트 암호화는 아직 없다. 패키지 SHA256은 손상 검사용이며 배포자 인증/코드 서명을 대신하지 않는다.

## 취소와 실패

진행률 표시 중 취소할 수 있다. 게임 EXE와 에디터 ZIP은 임시 출력이 완성된 후 교체하므로 실패·취소 시 기존 출력과 원본 프로젝트를 보존한다. 프로젝트에서 참조한 스크립트나 필수 런타임이 빠지면 이유를 알려준다. 링크와 junction은 자동으로 따라가지 않는다.

Debug 엔진은 배포하지 않는다. Debug 에디터에서 내보낼 경우 Release bin 폴더를 선택해야 한다. 친구에게 전달할 때는 Release 에디터 ZIP을 사용한다.

## 개발자용 자동화

```powershell
GameExporter.exe --game "D:\MyProject\Game.e999project" "D:\Exports\MyGame.exe"
GameExporter.exe --editor-zip "D:\Exports\EngineStudio.zip" "D:\Release\bin"
GameExporter.exe --editor "D:\Exports\EngineStudio" "D:\Release\bin"
```

게임 내보내기의 마지막 인자로 다른 Release bin 폴더를 지정할 수 있다. GameLauncher.exe는 내보내기용 틀이며 자체로 게임 프로젝트가 들어 있지 않다.

## 구현 근거

압축은 [Windows Compression API](https://learn.microsoft.com/en-us/windows/win32/cmpapi/using-the-compression-api)의 XPRESS Huffman을 사용한다. Visual C++ DLL은 System32의 임의 파일이 아니라 설치된 Visual Studio의 정식 Redist 디렉터리에서 가져온다. [Microsoft의 app-local 배포 설명](https://learn.microsoft.com/en-us/cpp/windows/determining-which-dlls-to-redistribute?view=msvc-170)을 참고한다. Ruby LICENSE와 PhysX 라이선스를 함께 배포한다.
