# Engine Studio 전체 사용 설명서

작성 기준: 2026년 10월 10일의 Qt 에디터 구현. 이 문서는 사용자용 안내이며, 프로젝트 생성부터 편집·실행·검사·배포까지 현재 제공하는 기능을 설명합니다. 메뉴 이름은 화면에 표시되는 영문을 그대로 적었습니다.

예전 개발 기록에는 30FPS 미리보기, 월드 축만 사용, 캐릭터 RT 미지원 등 당시의 설명이 남아 있습니다. 현재 사용법은 이 문서를 먼저 보고, 세부 구현은 마지막의 참고 문서를 확인하세요.

## 목차

1. [처음 시작하기](#1-처음-시작하기)
2. [화면과 패널](#2-화면과-패널)
3. [프로젝트와 파일 관리](#3-프로젝트와-파일-관리)
4. [저장·백업·자동 복구](#4-저장백업자동-복구)
5. [뷰포트와 카메라 조작](#5-뷰포트와-카메라-조작)
6. [장면과 기즈모 편집](#6-장면과-기즈모-편집)
7. [Inspector 사용법](#7-inspector-사용법)
8. [에셋 가져오기와 관리](#8-에셋-가져오기와-관리)
9. [조명과 시작 카메라](#9-조명과-시작-카메라)
10. [그룹·부모·프리팹](#10-그룹부모프리팹)
11. [여러 장면 만들기](#11-여러-장면-만들기)
12. [Ruby 코드 작성과 연결](#12-ruby-코드-작성과-연결)
13. [미리보기·Run·Pause·Step](#13-미리보기runpausestep)
14. [래스터·RT·해상도 설정](#14-래스터rt해상도-설정)
15. [DLSS와 모든 RT 조절 항목](#15-dlss와-모든-rt-조절-항목)
16. [캐릭터·모션 실험실](#16-캐릭터모션-실험실)
17. [애니메이션 제작 도구](#17-애니메이션-제작-도구)
18. [물리·게임 상태·소리·게임 UI](#18-물리게임-상태소리게임-ui)
19. [게임플레이와 캐릭터 기능](#19-게임플레이와-캐릭터-기능)
20. [실행 오류와 상태 추적](#20-실행-오류와-상태-추적)
21. [성능 분석](#21-성능-분석)
22. [게임·에디터 배포](#22-게임에디터-배포)
23. [따라 만드는 세 가지 세팅](#23-따라-만드는-세-가지-세팅)
24. [문제 해결](#24-문제-해결)
25. [메뉴와 단축키 찾아보기](#25-메뉴와-단축키-찾아보기)
26. [지원 범위와 참고 문서](#26-지원-범위와-참고-문서)
27. [SHaRC 간접광 캐시](#27-sharc-간접광-캐시)

## 1. 처음 시작하기

### 에디터 실행

배포 ZIP을 받았다면 전체 압축을 풀고 `EngineStudio/Editor.exe`를 실행합니다. 실행 파일만 따로 빼서 실행하지 마세요. 옆에 있는 엔진 리소스·Qt·Ruby·셰이더·런타임 파일도 필요합니다. 개발과 공유에는 Release 에디터를 사용합니다.

시작하면 Engine999 로고 화면이 잠깐 표시된 뒤 프로젝트 선택 창이 열립니다. 여기서 새 프로젝트를 만들거나 기존 `.e999project`를 엽니다. **New project…**는 프로젝트 이름·위치(기본 `문서\Engine999 Projects`)·템플릿(Empty scene, Starter, Graphics gallery, Movement, Third-person character, Advanced gameplay, Game systems, Physics showcase, Ray tracing / DLSS)을 고르면 `위치\이름\이름.e999project` 폴더를 자동으로 만듭니다. 임시 테스트로 시작했다면 실제 작업 전에 **Save all**로 저장하세요(같은 이름·위치 창이 열림). 창 제목에 `Temporary`가 있으면 아직 임시 프로젝트입니다.

로고 화면은 에디터 옆 `Assets/Editor/Splash.png`가 있으면 그 그림을 씁니다(`Editor.exe --save-splash 파일.png`로 기본 그림을 저장해 편집할 수 있음). 에디터는 콘솔 창 없이 실행되며 엔진·에디터 메시지는 `%LOCALAPPDATA%\Engine999\Studio\Logs\Engine999-<시각>.log`에 세션마다 기록합니다(최근 20개 유지). 프로젝트 선택 창의 **Open log folder** 또는 **File → Open log folder**로 엽니다.

### 첫 장면을 만드는 순서

1. **New project…**(또는 **File → New project from template...**)에서 Starter 또는 Empty scene으로 프로젝트를 만듭니다.
2. **Scene objects → Editable scene**을 눌러 직접 편집할 장면을 만듭니다. 처음의 갤러리는 엔진 확인용 내장 장면입니다.
3. **Assets**에서 `Assets/Primitives/BasicFloor.E999`를 선택하고 **Place**를 누릅니다.
4. **Import…**로 모델 GLB를 가져오고 **Place**로 배치합니다.
5. 모델을 선택하고 **Focus**로 화면에 맞춥니다. 위치와 크기는 Inspector에서 바꿉니다.
6. **Point light / Spot light**로 조명을 배치합니다.
7. **Free view**에서 구도를 잡고 **Capture view**로 카메라를 만든 뒤 **Start camera**를 지정합니다.
8. **Save all → Project → Save and validate project → Run**으로 확인합니다.
9. **Stop**하면 원래 편집 장면으로 돌아옵니다.

처음에는 바닥·모델 하나·조명·카메라만 사용하세요. 움직임은 동작하는 예제 프로젝트를 열어 조금씩 수정하면서 익힐 수 있습니다.

### 바로 실행할 수 있는 예제

File 메뉴에서 아래 항목을 고르고 이름과 위치를 정하면 새 폴더에 만들어집니다. 같은 이름의 폴더에 다른 파일이 있으면 만들지 않으므로 기존 게임 폴더를 덮어쓰지 않습니다.

| File 메뉴 항목 | 확인할 내용 |
|---|---|
| New movement test project… | 기본 이동과 실행 흐름 |
| New game systems test project… | 이동·문·소리·게임 UI·체크포인트 |
| New skeletal character test project… | 뼈 애니메이션·표정·머리카락/옷 뼈·래그돌 |
| New advanced gameplay test project… | 이동·전투·적·대화·아이템·퀘스트 |
| New standalone RT / DLSS 4.5 test project… | 독립 RT·DLSS·조명과 반사 |

**File → New project…**의 **2D platformer** 템플릿은 pixel art 횡스크롤 예제입니다. A/D와 Space로 움직이고 점프하면서 coin을 모아 깃발까지 가면 됩니다.

예제의 키는 해당 예제 Ruby 코드에서 정의합니다. 모든 게임에 공통으로 강제되는 조작키가 아닙니다.

## 2. 화면과 패널

| 화면 요소 | 용도 |
|---|---|
| Viewport | 장면 보기·선택·배치·실행 화면 |
| Scene objects | 물체·그룹·조명·카메라 계층 목록 |
| Inspector | 선택한 물체의 속성 수정 |
| Assets (Viewport 옆 탭) | 모델·이미지·음원·애니메이션·프리팹 가져오기·다듬기·배치. **View → Assets** (Ctrl+Shift+A) |
| Project | 프로젝트 파일 목록, 파일 검색·열기 |
| VS Code (별도 창) | Ruby 스크립트 편집, 자동 완성, F5 실행, F9 중단점 (12장) |
| Console | 스크립트 출력과 상세 실행 메시지 |
| Issues | 오류 시각·발생 단계·메시지와 파일 위치 |
| Runtime inspection | 실행 상태·물체 위치·스크립트 watch 값 |
| DLSS 4.5 / standalone RT | RT 미리보기와 렌더 옵션 |
| Character / motion laboratory | 캐릭터 클립·표정·재질 임시 확인 |
| Animation authoring | 클립·키프레임·블렌드·이벤트 제작 |
| Performance analysis | 프레임 시간·하위 1%·GPU 시간 비교 |

패널 제목을 드래그하면 다른 위치에 붙이거나 탭으로 합치거나 별도 창으로 분리할 수 있습니다. 숨긴 패널은 **View** 메뉴에서 다시 켭니다. **View → Reset layout**은 기본 배치를 복구합니다. 일반 실행에서는 창 크기와 패널 배치가 다음 실행에 복원됩니다. 닫을 때 전체 화면이었으면 전체 화면으로, 최대화였으면 최대화로, 일반 창이었으면 그 자리와 크기로 다시 열립니다(그 자리가 지금 연결된 화면 밖이면 기본 위치). 마지막에 보던 탭(Viewport / Assets)과 Assets의 내부 탭·폴더·칸 크기도 기억합니다. **View → Full screen**(Alt+Enter)으로 전체 화면을 켜고 끕니다. 전체 화면에서도 Print Screen(캡처 도구)과 다른 창이 위에 뜹니다.

**View → Reload theme**는 수정한 `Assets/Editor/Theme.qss`를 다시 읽습니다. 테마 변경은 화면 색·간격 등의 꾸미기이며 게임 그래픽 설정과 별개입니다.

## 3. 프로젝트와 파일 관리

### 폴더 구성

```text
MyGame/
  Project.e999project        시작 장면과 프로젝트 정보
  Second.e999project         추가 장면을 만든 경우
  Game.id                   게임 저장 데이터의 식별자
  Scripts/
    Engine.rb               공통 실행 코드와 그래픽 설정
    Player.rb               물체에 연결하는 동작 코드
  Assets/
    Primitives/             기본 평면 등
    ...                     가져온 모델·텍스처·음원·프리팹
```

파일 이름과 하위 폴더는 프로젝트마다 달라질 수 있습니다. 다른 PC로 옮길 때는 `.e999project` 하나가 아니라 **Scripts·Assets·추가 장면·Game.id를 포함한 프로젝트 폴더 전체**를 복사합니다. 같은 게임의 세이브를 계속 쓰려면 Game.id를 유지합니다.

### 열기·찾기·갱신

| 조작 | 동작 |
|---|---|
| File → Open project | 기존 프로젝트 열기 |
| File → Recent projects | 최근 프로젝트 다시 열기 |
| 프로젝트 파일 드롭 | 해당 프로젝트 열기 |
| 프로젝트 파일이 하나인 폴더 드롭 | 그 안의 프로젝트 열기 |
| Project → Open project folder | 탐색기로 현재 폴더 열기 |
| Project 패널 Filter files… | 표시할 파일 필터링 |
| 파일 더블클릭 | 텍스트 파일(Ruby, JSON, Markdown 등)을 VS Code로 열기 |
| Refresh files | 외부에서 추가한 파일 목록 갱신 |
| Project → Reload project from disk… | 외부에서 변경한 장면/프로젝트 메타데이터 다시 읽기 |

프로젝트 전환 시 미저장 변경이 있으면 저장·버리기·취소를 선택합니다.

### 팀과 프로젝트 공유

프로젝트 폴더 전체를 Git 저장소로 팀원과 주고받습니다. 같은 시간에 같은 장면을 함께 편집하는 기능은 아니며, 각자 작업한 뒤 동기화합니다. [Git for Windows](https://git-scm.com)가 필요하고, 저장소는 GitHub·GitLab 등에 미리 빈 상태로 만들어 둡니다.

| 메뉴 | 동작 |
|---|---|
| Project → Share → Share this project… | 저장소 주소를 넣으면 프로젝트 폴더를 올립니다. |
| Project → Share → Open shared project… | 주소와 놓을 폴더를 고르면 프로젝트를 받아서 엽니다. |
| Project → Share → Sync with team… | 내 변경을 올리고 팀의 변경을 받습니다. 받은 내용이 있으면 프로젝트를 다시 읽습니다. |

- 로그인은 Git이 띄우는 창에서 합니다. 주소에 비밀번호나 토큰을 넣으면 거부합니다.
- 서로 다른 파일과, 스크립트의 서로 다른 줄은 자동으로 합칩니다.
- 같은 장면을 양쪽이 바꾸거나 스크립트의 같은 줄을 양쪽이 바꾸면 충돌 창이 뜨고, 파일마다 **Mine** 또는 **Theirs**를 고릅니다. 장면은 파일 단위로 고르므로 고르지 않은 쪽의 변경은 현재 파일에서 빠집니다(Git 기록에는 남습니다). 그래서 **한 장면은 한 사람씩 작업**하는 편이 좋습니다. 충돌 창을 취소하면 아무것도 올리지 않고, 내 작업은 그대로 둔 채 다음 동기화에서 다시 묻습니다.
- 공유 시 만드는 `.gitignore`는 `.editor/`(개인 애니메이션 초안), IDE 폴더, `*.log`, `*.exe`를 제외합니다. 이미 있는 `.gitignore`, `.gitattributes`는 덮어쓰지 않습니다.
- GitHub는 100 MiB가 넘는 파일을 거부합니다. 그런 파일이 있으면 경고합니다. 저장소에서 Git LFS를 직접 설정하면 그대로 동작하지만, 에디터가 LFS를 자동으로 설정하지는 않습니다.
- **스크립트는 Run할 때 내 PC에서 실행됩니다.** 믿을 수 있는 사람의 프로젝트만 받으세요.

## 4. 저장·백업·자동 복구

| 기능 | 방법과 저장 범위 |
|---|---|
| 장면 저장 | Ctrl+S / Save. 장면과 프로젝트 저장 (스크립트는 VS Code에서 저장) |
| 전체 저장 | Ctrl+Shift+S / Save all. 장면·저장 대상 애니메이션 초안 |
| 프로젝트 복사 저장 | File → Save project as… |
| 미저장 장면 복구 | File → Recover unsaved scene… |

**Save project as**로 다른 빈 폴더에 저장하면 Scripts와 Assets도 함께 복사합니다. 단순한 파일명 변경과 별도 게임 만들기는 다르므로, 새 게임으로 복사할 때 Game.id의 사용 여부도 확인하세요.

장면을 바꾸면 창 제목에 `*`가 표시됩니다. 종료·프로젝트 전환에서 **Save / Discard / Cancel**을 선택합니다. Cancel은 현재 작업을 유지합니다.

스크립트는 VS Code가 저장합니다. 에디터는 저장된 스크립트를 바로 다시 읽어 미리보기와 실행 중인 게임에 반영하고, 스크립트 파일을 직접 쓰지 않습니다. 장면 파일을 다른 곳에서 바꿨다면 에디터는 오래된 내용으로 덮어쓰지 않습니다. **Project → Reload project from disk**로 다시 읽으세요.

30초마다 미저장 장면의 별도 복구 초안을 기록합니다. 애니메이션 제작 초안은 프로젝트의 `.editor/animation-drafts`에 별도로 보관합니다. **복구 초안은 실제 프로젝트 자동 저장이나 전체 모델·텍스처 백업을 대신하지 않습니다.** 실행 상태와 Undo 기록 자체도 복구 대상이 아닙니다.

비정상 종료 후 다시 켜면 복구를 제안합니다. 복원된 장면을 확인하고 Save all을 눌러 확정하세요. 1.2.x의 내장 코드 탭에 남아 있던 스크립트 초안은 원본 옆에 `<파일명>.recovered.txt`로 저장되며, 스크립트 원본은 바뀌지 않습니다. 외부에서 원본이 바뀌었다면 충돌 확인이 계속 적용됩니다.

## 5. 뷰포트와 카메라 조작

**Viewport를 클릭해 키보드 입력 위치를 지정한 뒤** 조작합니다. 코드나 숫자 입력 칸에 포커스가 있으면 그곳으로 입력됩니다.

| 편집용 자유 카메라 조작 | 결과 |
|---|---|
| 오른쪽 버튼 드래그 | 시점 회전 |
| 가운데 버튼 드래그 | 화면 평면 이동 |
| 마우스 휠 | 앞뒤 이동 |
| W / A / S / D | 앞·왼쪽·뒤·오른쪽 이동 |
| Q / E | 수직 이동 |
| Shift | 이동 가속 |
| Scene objects → Focus | 선택 물체를 보기 좋은 위치로 맞춤 |
| Free view | 자유 카메라로 보기 |
| View camera | 선택한 장면 카메라로 보기 |

View camera에서는 저장한 카메라의 구도로 확인하므로 자유 카메라 입력을 중복 적용하지 않습니다. 계속 이동하려면 Free view로 돌아오세요. 게임 실행 중 조작은 해당 프로젝트 스크립트의 입력 설정을 따릅니다.

편집용 카메라를 옮긴 것만으로 게임 시작 구도가 저장되지는 않습니다. **Capture view → Start camera**를 사용해야 합니다.

## 6. 장면과 기즈모 편집

### 장면 선택과 기본 작업

Scene objects 목록 또는 Viewport의 물체를 클릭해 선택합니다. 물체 선택은 모델 경계 상자 기준이라 빈 부분이 있는 모델에서는 보이는 삼각형과 선택 영역이 다를 수 있습니다. 조명·카메라의 편집용 선 표시도 선택할 수 있습니다.

| 기능 | 사용 방법 |
|---|---|
| Editable scene | 내장 갤러리를 편집 장면으로 전환 |
| Duplicate | 선택 물체 복제. Ctrl+D도 사용 가능 |
| Delete | 선택 물체 삭제 |
| Focus | 선택한 물체에 시점 맞춤 |
| Undo / Redo | 장면 변경 되돌리기 / 다시 적용 |
| Ctrl/Shift로 목록 선택 | 여러 물체 선택 |
| Viewport 클릭 | 커서 아래 물체 선택(메시 모양대로). 그룹·프리팹 안의 물체는 처음에 바깥 그룹이 잡히고, 그 상태에서 다시 누르면 누른 물체가 잡힘. 빈 곳을 누르면 선택 해제 |
| Ctrl+Viewport 클릭 | 선택에 더하기 / 빼기 |
| Drop to ground (End) | 선택 물체를 바로 아래 표면(다른 물체) 위로 내려놓음. 아래에 아무것도 없으면 Y=0 바닥. 여러 개를 고르면 낮은 것부터 내려 서로 쌓임. Undo 한 번으로 되돌림 |

갤러리의 물체를 직접 편집하는 방식이 아닙니다. Editable scene으로 바꾸면 테스트 갤러리 대신 제작 장면을 사용하며, 직후 Undo로 이전 장면을 복원할 수 있습니다.

### 기즈모 모드

상단 도구 모음의 모드를 선택하거나 Unity처럼 **W / E / R / Y** 키로 바꾸고 색 손잡이를 드래그합니다. **빨강 X, 초록 Y, 파랑 Z**입니다. 마우스를 올린 손잡이가 노랗게 바뀌며, 그 상태에서 누르면 그 손잡이가 잡힙니다.

| 모드 (키) | 조작 |
|---|---|
| Move (W) | 화살표는 한 축, 색 사각형은 두 축 평면(카메라 쪽 사분면에 표시), 중앙 흰 사각형은 화면 평면 이동. 기본 모드 |
| Rotate XYZ (E) | X/Y/Z 회전 링 드래그. 카메라를 향한 앞쪽 반만 표시·선택. 바깥 흰 링은 화면 방향 축으로 회전 |
| Scale (R) | 축 끝 크기 손잡이, 중앙 손잡이는 함께 확대/축소 |
| Move + Rotate XYZ (Y) | 이동 화살표와 회전 링을 함께 사용. 커서에 가장 가까운 손잡이가 잡힘 |
| Rotate XYZ 버튼 | 회전 전용 모드로 바로 전환 |

정면을 향한 링은 커서를 그대로 따라 돌고, 옆에서 본 링은 링을 따라 끄는 거리만큼(링 반지름만큼 끌면 약 57°) 돕니다.

중심은 렌더링되는 메시 경계의 중심입니다. **Object XYZ**는 물체의 방향을 따르고, **World XYZ**는 세계 좌표축을 따릅니다. 정면으로 겹쳐 식별하기 어려운 이동/크기 축은 일부 숨겨질 수 있습니다. 시점을 돌리거나 Inspector 수치를 사용하세요.

물리 몸체가 있는 물체를 선택하면 실제 충돌 범위가 선으로 보입니다(초록 Static, 파랑 Dynamic, 노랑 Kinematic). 상단 **Colliders**를 켜면 모든 몸체의 충돌 범위를 함께 봅니다. 큐브·모델은 경계 상자, 구는 구로 표시하며, 스크립트로만 정하는 캡슐·볼록 껍질·삼각형 메시·트리거는 여기 표시되지 않습니다.

드래그 한 번이 Undo 한 번입니다. **ESC**로 진행 중인 드래그를 취소합니다. 포커스나 마우스 캡처를 잃어도 취소됩니다. 기즈모와 물체는 같은 렌더 프레임에 표시됩니다.

### 스냅

기본 Snap은 꺼져 있습니다. **Snap 체크** 또는 **Ctrl을 누른 채 드래그**하면 간격에 맞춥니다.

| 상단 입력 | 뜻 | 기본값 |
|---|---|---|
| Move | 이동 간격 | 1 |
| Angle | 회전 간격, 도 단위 | 15 |
| Scale | 크기 변화 간격 | 0.1 |

**World XYZ**에서 이동 스냅은 격자에 딱 맞춥니다. 위치가 Move 간격의 배수(1, 2, 3 …)가 됩니다. **Object XYZ**에서는 처음 위치에서 간격만큼씩 움직입니다. 조명을 벽이나 천장에 정확히 맞출 때는 World XYZ + Ctrl 드래그를 쓰세요.

비균등 크기와 회전·부모 관계로 표현할 수 없는 전단 변환이 생기면 조작을 취소하고 이유를 표시합니다. 부모 크기를 균등하게 맞추거나 부모를 분리한 뒤 다시 시도하세요.

## 7. Inspector 사용법

Inspector는 **선택한 물체의 종류에 맞는 항목만** 표시합니다. 이름과 위치·회전·크기·재질·광원·카메라 숫자는 입력 중 즉시 반영되며, 입력을 마치면 한 번의 편집으로 확정됩니다. 유효하지 않은 입력은 직전 정상 값을 유지합니다. **Apply properties**로 현재 속성 입력을 명시적으로 적용할 수도 있습니다.

| 항목 | 의미 |
|---|---|
| Object ID | 장면 내 식별 번호. Ruby 명령에서 사용할 수 있음 |
| Name | 목록에 표시할 이름 |
| Parent | 부모 또는 Scene root 지정 |
| Model asset | 모델 리소스 선택 |
| Position XYZ | 위치. 부모가 있으면 부모 기준 로컬 값 |
| Rotation XYZ | 회전. Inspector에서는 도 단위 |
| Scale XYZ | 크기 배율 |
| Color RGB | 색 값 |
| Override imported material | 가져온 모델의 원래 재질 대신 편집 값을 사용 |
| Roughness | 표면 거칠기 |
| Metallic | 금속성 |
| Albedo / Normal / Roughness / Metallic maps | 색·표면 방향·거칠기·금속성 텍스처 |
| Ruby script | 객체 Ruby 파일 연결. None은 연결 없음. **New...**: 템플릿으로 새 스크립트를 만들어 선택 물체에 연결하고 VS Code로 엶(이름은 물체 이름에서 제안). **Open**: 연결된 스크립트를 VS Code로 엶 |
| Script values | 연결한 스크립트의 `param :speed, 4.0, 0..20` 줄마다 생기는 칸. 바꾼 값만 저장(굵은 이름), ↺로 기본값 복귀 (`ScriptGuide.md` 4장) |
| GPU rigid body | 물리 없음 / Static / Dynamic / Kinematic |
| Mass / Friction / Restitution | 질량 / 마찰 / 반발 |
| Collision layer / Trigger | 충돌 레이어 0..31 / 충돌 없이 들어옴·나감만 알리는 트리거 (스크립트의 `physics.body` 옵션이 있으면 그 값이 우선) |
| Enabled | 조명·카메라 활성화 |
| Casts shadow | 조명 그림자 사용 여부 |
| Intensity / Range | 조명 밝기 / 범위 |
| Inner / Outer angle | 스포트라이트 안쪽·바깥쪽 반각, 도 단위 |
| FOV | 카메라 시야각 |
| Start camera | 게임 시작 카메라 지정 |

Hierarchy 위의 **Search objects** 칸(Ctrl+F)은 이름·종류·스크립트 이름으로 목록을 거릅니다. 띄어 쓴 단어는 모두 맞아야 하고, 찾은 물체의 부모는 함께 보입니다. Esc로 지웁니다.

모델 원래 재질을 유지하려면 Override material을 끕니다. 숫자를 바꿨는데 재질이 그대로라면 이 체크와 텍스처 사용 여부를 먼저 확인하세요.

물리 body는 메시 물체에 지정하며 자식 물체도 됩니다. Static/Kinematic 자식은 부모를 따라가고 Dynamic 자식은 물리가 위치를 정합니다. 조명·카메라·그룹에 강체를 붙이는 방식이 아닙니다.

## 8. 에셋 가져오기와 관리

### 지원 파일과 배치

| 파일 | 가져온 후 용도 |
|---|---|
| GLB / E999 | 정적 모델 또는 지원 스켈레탈 모델 |
| PNG / JPG / JPEG / BMP | 텍스처·이미지 확인 |
| WAV | 게임 음원. Assets/Audio에 가져오기 |
| .e999anim | 노드 키프레임 애니메이션 |
| .e999prefab | 프로젝트 안의 프리팹 배치 |

### Assets 탭

Assets는 가운데 문서 영역에서 Viewport 탭 옆에 있습니다. **View → Assets**(Ctrl+Shift+A)는 Viewport와 Assets 탭을 오갑니다. 왼쪽 dock에는 Scene objects만 남습니다.

| 탭 | 구성 |
|---|---|
| Browse | 왼쪽 폴더 트리(처음에는 Assets 아래 폴더가 접혀 있음) · 가운데 썸네일 그리드(현재 폴더의 하위 폴더와 파일, 슬라이더로 크기 조절) · 오른쪽 Refine(미리보기, 모델 정보, 애니메이션 클립, 3D preview, Place in scene) |
| Import | 파일을 끌어다 놓는 영역, Import assets, Reimport from source, Link Blender source, Refresh asset list |
| Materials | 재질 그래프 목록(New / Edit)과 텍스처 그리드. 텍스처를 고르고 Albedo / Normal / Roughness / Metallic / Height로 선택 물체에 지정 |

- 그리드의 파일을 Viewport 탭 위로 끌면 탭이 바뀌고, 놓은 자리에 배치됩니다. 더블클릭과 오른쪽 클릭 메뉴는 아래 표와 같습니다.
- 필터 칸에 글자를 넣으면 폴더와 상관없이 맞는 파일을 모두 보여 줍니다.
- 폴더를 오른쪽 클릭하면 Show in Explorer로 탐색기를 엽니다.
- 폴더 트리의 두 번째 루트 **Built-in**은 Engine999에 들어 있는 기본 에셋 팩입니다(Cameras / Lights / Scene / Shapes: Camera, Free-fly camera, Walking camera, Point / Spot light, Flickering / Pulsing light, Cube, Sphere, Physics cube / ball, Spinning cube, Decal, Audio source). 프로젝트의 Assets 폴더가 아니라 에디터 설치 폴더(Assets/Studio/Library)에 따로 저장되고 읽기 전용입니다. Viewport로 끌어 놓으면 놓은 자리에(도형은 바닥 위, 조명·카메라는 그 위 공중), 더블클릭이나 오른쪽 클릭 → Add to scene은 화면 앞에 만듭니다. 동작이 붙은 항목(Free-fly camera 등)은 예제 스크립트를 프로젝트 Scripts/에 복사해 붙입니다(같은 이름 파일이 있으면 덮어쓰지 않고 그 파일을 씁니다).
- Scene objects 목록을 오른쪽 클릭해도 같은 기본 에셋이 분류별 메뉴(Cameras, Lights, Scene, Shapes)로 바로 나옵니다. 카메라 보기 명령(View camera, Free view, Capture view)은 카메라를 선택했을 때 같은 메뉴와 Scene → Camera view에 있습니다.

**Import…**는 원본을 프로젝트 Assets에 복사하고 필요한 모델 텍스처도 함께 보관합니다(파일 하나 최대 2 GiB, E999 형식의 한도). 한 번 읽은 모델과 텍스처는 에디터를 닫거나 다른 프로젝트를 열 때까지 GPU 메모리에 남아, Run·Stop·장면 전환 때 다시 읽지 않습니다(파일이 바뀐 모델은 다시 읽음). GLB는 엔진용 E999 모델로 변환합니다. Blender 원본 `.blend`와 FBX는 직접 가져오지 않으므로 Blender에서 GLB로 내보내세요.

| Assets 기능 | 동작 |
|---|---|
| Filter assets… | 파일 이름/경로로 목록 필터 |
| Refresh | 외부 변경 후 목록과 리소스 갱신 |
| 에셋 선택 | 이미지 미리보기 또는 모델 정보 확인 |
| 3D preview | 선택 모델만 보기 |
| Scene → Return from asset preview to scene | 실제 편집 장면으로 복귀 |
| Place | 모델/프리팹을 장면에 배치 |
| 모델/프리팹 더블클릭 | 배치 |
| 이미지 더블클릭 | 선택 메시의 Albedo에 지정 |
| Materials 탭 Albedo / Normal / Roughness / Metallic / Height | 선택 이미지를 해당 텍스처 슬롯에 지정 |
| Rename | 이름 변경과 지원되는 참조 갱신 |
| Delete | 사용 여부 검사 후 삭제 가능한 파일을 휴지통으로 이동 |

현재 장면이나 편집 기록에서 쓰는 파일·모델 텍스처 의존 파일은 바로 삭제할 수 없습니다. 다른 장면/프리팹이 참조하는 에셋도 먼저 참조를 정리해야 합니다. 가져오기·파일 이름 변경·원본 파일 쓰기는 장면 Undo와 구분합니다.

### 드래그 앤 드롭

편집 장면에 모델/프리팹을 드롭하면 마우스 아래 **물체 표면**(바닥 모델, 상자, 지형 등) 위에 놓습니다. 모델은 가장 낮은 점이 그 표면에 닿게 올려 놓습니다. 커서 아래에 물체가 없으면 Y=0 평면에 놓고, 바닥을 향하지 않는 시점에서는 화면 앞 10 단위에 놓습니다.

외부 GLB/E999/텍스처를 드롭하면 프로젝트에 가져온 뒤 배치하거나 할당합니다. 텍스처는 선택한 메시의 Albedo에 적용합니다. Run 중이거나 에셋 단독 미리보기 상태라면 먼저 Stop/Return to scene을 사용하세요.

### 기본 바닥

`Assets/Primitives/BasicFloor.E999`는 10×10 크기의 Y-up XZ 평면입니다. 회색 양면 재질이며 정점 4개·삼각형 2개입니다. Place/드래그로 배치하고 Scale을 바꿉니다. **그림이 있는 바닥과 충돌하는 바닥은 별개**이므로 캐릭터를 올릴 때는 물리 설정도 연결하세요.

### Blender 수정 후 Reimport

1. Assets에서 가져온 E999 모델을 선택합니다.
2. **Source…**로 Blender에서 내보낸 GLB 원본을 연결합니다.
3. Blender에서 수정하고 같은 원본 GLB를 다시 내보냅니다.
4. 에디터에서 **Reimport**를 누릅니다.
5. 현재 클립 유지 질문에 **Yes**면 에디터에서 만든 기존 클립을 유지하고, **No**면 원본 GLB 클립을 사용합니다.

모델 경로를 갱신하면서 배치·ID·변환·스크립트·프리팹 연결을 유지합니다. 뼈 구조가 달라지면 기존 클립 유지를 거부할 수 있습니다. 이전 모델은 `.previous`로 보관합니다. 원본 연결은 PC의 에디터 설정에 기억하므로 다른 PC에서는 다시 연결할 수 있습니다. 자동 Blender 동기화가 아니라 명시적인 Reimport입니다.

## 9. 조명과 시작 카메라

### 조명

Scene objects의 **Point light / Spot light**로 추가합니다. 기즈모나 Inspector로 옮기고 색·밝기·범위·그림자를 조절합니다. 스포트라이트 정면은 로컬 +Z입니다. Inner angle은 Outer angle보다 클 수 없습니다. Scale 대신 Range로 범위를 바꿉니다.

첫 사용자 조명을 추가하면 기본 조명 두 개를 끕니다. 다시 쓰려면 **Default lights**를 켭니다. 마지막 사용자 조명을 지워도 기본 조명이 자동으로 켜지지는 않습니다. 기본 조명은 점광원 하나와 **카메라에 붙어 정면을 비추는 손전등** 하나라서, 카메라를 움직이면 원뿔 모양 빛이 따라다닙니다.

조명은 장면당 16384개까지 둘 수 있습니다. RT는 32개 이하면 모든 조명을 정확히 계산합니다(각 지점에서 범위 안의 조명만 그림자 광선을 씀). 그보다 많으면 조명 그리드가 자동으로 켜져 각 지점은 범위(range)가 닿는 조명만 봅니다. 닿는 조명이 적은 지점은 정확히, 많은 지점은 그 안에서 골라 계산하므로, 노이즈와 비용은 장면 전체 조명 수가 아니라 한 지점에 닿는 조명 수를 따릅니다. 조명 range는 필요한 만큼만 주세요. 래스터는 카메라 기준으로 영향이 큰 8개만 그립니다.

편집 화면에는 점광원 아이콘과 스포트라이트 원뿔이 표시됩니다. Run에서는 편집용 표시를 숨깁니다. 조명을 모두 꺼도 Engine.rb의 환경광과 Sun 때문에 화면이 완전히 검게 되지는 않을 수 있습니다.

### 시작 카메라

**Camera**로 노드를 추가하면 첫 카메라를 시작 카메라로 지정합니다. Inspector에서 위치·회전·FOV(10~120도)·Enabled·Start camera를 설정합니다. 시작 카메라는 동시에 하나입니다.

구도를 잡는 가장 쉬운 방법은 **Free view → 원하는 위치로 이동 → Capture view**입니다. 선택한 카메라가 있으면 그 카메라를 갱신하고, 없으면 새 카메라를 만듭니다. View camera로 결과를 확인한 뒤 Save all을 누르세요.

카메라를 부모에 붙이면 부모 움직임을 따라갑니다. 게임 스크립트의 `camera.look_at`, `camera.follow`, `camera.orbit` 등이 위치를 제어하면 저장된 시작 위치보다 그 제어가 우선합니다.

## 10. 그룹·부모·프리팹

### 그룹과 부모

목록에서 Ctrl/Shift로 여러 물체를 선택한 뒤 **Group selected**를 누릅니다. 선택 없이 누르면 빈 그룹을 만듭니다. 그룹은 보이지 않는 변환 노드이며 자식 물체를 함께 이동·회전·확대합니다.

Inspector의 **Parent**로 부모를 바꾸거나 **Scene root**로 분리합니다. 부모 변경은 현재 월드 위치를 유지하고 표시 수치를 새 부모 기준으로 바꿉니다. 순환 부모 관계와 표현할 수 없는 변환은 거부합니다.

**Ungroup**은 그룹을 제거하고 자식을 위 부모에 붙이며 현재 월드 변환을 유지합니다. 그룹 복제는 자식도 복제하고 새 ID를 부여합니다. 그룹 삭제는 하위 물체도 제거합니다.

### 프리팹

프리팹은 반복해서 배치할 물체 묶음의 원본입니다. 조명·모델·스크립트·자식 배치 등을 묶을 때 사용합니다.

| 기능 | 동작 |
|---|---|
| Save prefab | 선택 물체/그룹의 하위 트리를 Assets의 .e999prefab에 저장하고 현재 배치본 연결 |
| Assets → Place / 드롭 | 새 ID의 연결된 배치본 생성 |
| Apply prefab | 연결된 루트의 편집 결과를 프리팹 원본에 적용 |
| Refresh instance | 선택 배치본을 원본 내용으로 갱신 |
| Unlink | 일반 물체로 바꿔 원본 연결 해제 |

Refresh instance는 루트 배치 변환을 유지하지만 자식의 로컬 수정과 속성은 원본으로 교체합니다. 자동으로 모든 배치본을 덮어쓰지 않습니다. 인스턴스 갱신은 Undo할 수 있지만 **프리팹 원본 파일 쓰기 자체는 장면 Undo 대상이 아닙니다.**

프리팹 파일만 다른 프로젝트로 보내면 모델·텍스처·스크립트가 빠질 수 있습니다. 관련 파일을 포함해 프로젝트로 공유하세요.

## 11. 여러 장면 만들기

**Project → New scene…**으로 같은 프로젝트 폴더에 다른 `.e999project`를 만듭니다. 상단 장면 선택 상자로 편집할 장면을 바꿉니다. 장면들은 Scripts와 Assets를 공유합니다.

게임에서 바꾸려면 Ruby의 `scene.load('Second.e999project')`를 사용합니다. 전환은 전체 장면을 다시 로드하는 방식이고 대형 맵 스트리밍은 아닙니다. 게임 창은 닫히지 않고 유지됩니다. 게임 상태 서비스의 데이터는 넘길 수 있지만 각 스크립트 실행은 다시 시작하므로 필요한 복원 코드를 작성하세요.

실행 중 바뀐 장면은 편집 원본을 바꾸지 않습니다. Stop하면 원래 편집 장면으로 돌아옵니다. 내보내기는 시작 장면과 같은 폴더의 추가 장면도 포함합니다.

### 2D 장면

**Scene → 2D scene**을 켜면 그 장면은 2D 전용 경로로 그려집니다.

- 화면은 정사영 카메라로 그립니다. 배경은 **Scene → 2D background colour...**에서 정한 단색입니다.
- RT, 하늘, 그림자, 구운 조명은 쓰지 않습니다.
- 물리는 X/Y 평면에서만 움직입니다.

- **Scene → Add → Sprite**(장면 오른쪽 클릭 메뉴의 **2D**에도 있음): 이미지 한 장이나 스프라이트 시트를 놓습니다.
  - Inspector에서 이미지를 고르고 **Fit image aspect**를 누르면 이미지 비율에 맞춰집니다.
  - **Sheet frames**(열 × 행)와 **Frame**, 애니메이션(첫 프레임, 개수, fps, Loop), 뒤집기, **Pixel art**(또렷한 점), 투명도, **Layer / Order**(그리기 순서)를 정합니다.
- **Scene → Add → Tilemap**: 칸 단위 지형입니다.
  - **New tilemap...**으로 `Assets/Tilemaps`에 `.e999tilemap`을 만들고 타일셋 이미지를 지정합니다.
  - **Paint tiles**를 켜고 타일 번호를 고른 뒤 뷰포트를 클릭하거나 드래그하면 지나간 칸이 칠해집니다. -1은 지우기입니다.
  - 칠한 내용은 바로 파일에 저장됩니다. **Ctrl+Z**는 버튼을 누른 뒤 뗄 때까지의 한 획을 통째로 되돌리고, Ctrl+Shift+Z는 다시 칠합니다.
  - 충돌하게 하려면 Tilemap에 **Static** 몸체를 주세요. 파일의 `solid` 줄에 있는 타일만 막힙니다. `oneway` 줄의 타일은 위에만 설 수 있는 발판입니다(아래에서 점프해 통과).
- **Parallax**(Sprite, Tilemap): 카메라를 따라 움직이는 비율입니다. 1은 보통, 0.5는 먼 배경, 0은 화면에 고정입니다. 템플릿의 구름은 0.4입니다.
- **9-slice**(Sprite): 이미지 테두리 폭을 픽셀로 주면 모서리는 그대로 두고 가운데만 늘립니다. 패널이나 길이가 다른 발판을 이미지 한 장으로 만들 때 씁니다.
- **2D 조명**: 2D 장면에 **Point light**나 **Spot light**를 넣으면 조명이 켜집니다. 조명이 하나도 없으면 예전처럼 모두 원래 밝기로 그립니다.
  - 조명은 z = 0에 놓이고 밝기 1.5, 거리 6(Spot은 10)으로 시작합니다. Spot은 +X 쪽을 비추며 Rotation Z로 돌립니다. **Range**에서 밝기가 0이 됩니다.
  - 빛이 닿지 않는 곳은 **2D ambient light...**(2D 메뉴)의 색입니다. 기본은 어두운 회색(0.4)입니다.
  - Sprite·Tilemap의 **2D light** 줄: **Lit**을 끄면 조명과 상관없이 원래 밝기입니다(하늘, 빛나는 물체, 동전). **Casts shadow**를 켜면 빛을 막습니다. Sprite는 이미지의 불투명한 부분, Tilemap은 `solid`·`oneway` 타일이 막습니다.
  - 그림자를 만드는 물체는 빛을 향한 가장자리(약 0.4 단위)만 밝고 안쪽은 어둡습니다. 땅 윗면이 밝고 흙 속은 어두운 모양이 됩니다.
  - 조명의 **Casts shadow**를 끄면 그 조명은 벽을 뚫고 비춥니다.
  - Sprite의 **Normal** 이미지(+Y가 위인 normal map)를 주면 빛 방향에 따라 입체감이 생깁니다.
  - 한 화면에 쓰이는 조명은 가까운 순서로 64개까지입니다.
- **카메라**: 카메라를 넣으면 z = -10에 놓입니다. **Camera size**는 화면 높이의 절반을 월드 단위로 정합니다. 16픽셀 = 1 단위로 맞추는 것이 기본입니다.
- **편집 화면 이동**: 오른쪽이나 가운데 버튼으로 드래그하면 화면이 움직이고, 휠로 확대/축소합니다.

스크립트 API(`sprite`, `tilemap`, `camera.size`)는 `Docs/ScriptGuide.md`의 "2D 게임"에 있습니다.
## 12. Ruby 코드 작성과 연결

스크립트 문법과 게임을 만드는 순서는 `ScriptGuide.md`에 정리되어 있습니다. 처음이라면 그 문서부터 보세요.

### 파일 만들기와 편집 (VS Code)

스크립트는 **VS Code**에서 편집합니다. 에디터 안의 코드 탭은 없어졌습니다. VS Code가 없다면 code.visualstudio.com에서 설치하세요.

- **File → Open in VS Code**(툴바 **Open in VS Code**)는 프로젝트 폴더를 VS Code로 엽니다.
- **File → New script** 또는 Inspector Ruby script 줄의 **New...**는 이름과 템플릿을 묻고 Scripts 안에 파일을 만든 뒤 VS Code에서 엽니다. 이미 있는 파일은 덮어쓰지 않습니다.

  | 템플릿 | 내용 |
  |---|---|
  | Empty object script | `start` / `update` 뼈대와 `param` 한 줄 |
  | Rotator | Y축으로 회전(Speed를 Inspector에서 조절) |
  | Player character | 캡슐 캐릭터 뼈대. 쓸 API와 순서만 주석으로 안내(움직임은 직접 작성) |
  | Trigger zone | 들어옴·나감을 알리는 영역(`on_trigger_enter` / `on_trigger_exit`) |
  | HUD (screen UI) | 화면 글자·버튼 뼈대. Ctrl+U로 Run 없이 배치 확인 |
- Project 목록에서 파일을 더블클릭하거나 Issues 항목을 더블클릭해도 VS Code가 그 파일과 그 줄을 엽니다.

처음 열 때 에디터가 **Engine999 VS Code extension**을 VS Code에 설치합니다. 업데이트된 에디터라면 새 버전으로 다시 설치합니다. 직접 설치하려면 **File → Install VS Code extension**을 쓰세요. 이미 열려 있던 VS Code 창은 한 번 다시 열어야(Reload Window) extension이 켜집니다.

extension이 하는 일:

- **자동 완성과 설명**: `ui.`, `input.`, `scene.`, `physics.` 같은 서비스 뒤에서 메서드를 보여 줍니다. `input.gamepad(0).`, `find('Door').`도 지원합니다. 마우스를 올리면 인수와 설명이 나옵니다. 목록은 설치된 엔진의 `Assets/Studio` 스크립트에서 읽습니다.
- **F5**: 에디터에서 지금 열린 장면을 Run합니다. 에디터가 이 프로젝트를 열고 있어야 합니다. 처음 실행하면 extension이 `.vscode/launch.json`을 만듭니다(이미 있으면 건드리지 않음).
- **F9 중단점**: Run 중 스크립트가 그 줄에 오면 **그 줄을 실행하기 직전에 멈추고** Run을 일시정지합니다. VS Code의 Variables 창에 지역 변수와 `@인스턴스` 변수가 나오고, 변수에 마우스를 올려도 값이 보입니다. 멈춘 동안 시간 제한(2초)은 적용되지 않습니다.
- 에디터 Console의 로그는 VS Code의 Debug Console에도 나옵니다.

| VS Code 키 | 동작 |
|---|---|
| **F5** Continue | 계속 실행하고 시뮬레이션도 재개 |
| **F10** Step over | 다음 줄에서 멈춤(호출한 메서드 안으로 들어가지 않음) |
| **F11** Step into | 메서드 안이라도 다음 실행 줄에서 멈춤 |
| **Shift+F11** Step out | 현재 메서드를 끝내고 호출한 곳에서 멈춤 |
| **Shift+F5** Stop | Run 종료 |

에디터의 Run 메뉴에도 같은 계속, 한 단계 진행 명령이 있습니다(F5, F10, F11, Shift+F11). 한 단계씩 진행할 때는 프로젝트 스크립트(Engine.rb와 객체 스크립트) 줄에서만 멈추고 엔진 서비스 코드 안에서는 멈추지 않습니다. 현재 틱이 끝나면 다음 틱의 첫 스크립트 줄에서 이어서 멈춥니다. 같은 중단점은 한 틱에 한 번만 멈춥니다. VS Code 디버그 연결이 끊기면 멈춰 있던 스크립트는 계속 실행됩니다.

VS Code 위치를 찾지 못하면 환경 변수 `E999_VSCODE`에 `Code.exe` 경로를 넣으세요. VS Code는 이 컴퓨터 안(127.0.0.1)에서만 에디터에 연결합니다.

### AI 도우미용 스킬북

새 프로젝트에는 **AI 스킬북**이 들어 있습니다. Claude Code, Codex, GitHub Copilot 같은 AI가 이 프로젝트에서 Engine999 스크립트를 제대로 쓰도록 알려 주는 파일입니다.

| 파일 | 읽는 AI |
|---|---|
| `AGENTS.md` | 공통 본문 (Codex, Copilot, Cursor 등) |
| `CLAUDE.md`, `.claude/skills/engine999-scripting/SKILL.md` | Claude Code |
| `.github/copilot-instructions.md` | GitHub Copilot |

내용은 프로젝트 구조, 스크립트 hook, 실수하기 쉬운 규칙(번호와 이름, 배열 위치, 라디안, 다음 프레임에 오는 결과), 서비스 목록, 그래픽 옵션은 건드리지 않는다는 규칙입니다. "배우고 싶다"고 하면 AI가 완성 코드 대신 힌트를 주고 리뷰하도록 하는 **멘토 모드**도 들어 있습니다. 예전 프로젝트에는 **Project → Add AI skill book**으로 넣습니다. 이미 있는 파일(직접 쓴 `AGENTS.md` 등)은 바꾸지 않고 없는 파일만 추가합니다.
### 실행되는 파일

`Scripts/Engine.rb`는 공통 그래픽 설정과 게임 동작을 담당합니다. 다른 Ruby 파일은 만들기만 했다고 자동 실행되지 않습니다. 물체를 선택하고 **Inspector → Script**로 연결합니다. Inspector의 선택 목록에는 Scripts 바로 아래의 객체 Ruby 파일이 나타납니다.

```ruby
# 물체에 연결할 간단한 동작 파일 예시
def start
  @elapsed = 0.0
end

def update(dt)
  @elapsed += dt
  debug.watch('elapsed', @elapsed)
end
```

`start`는 해당 실행이 시작될 때, `update(dt)`는 게임 업데이트 때 호출됩니다. 객체 스크립트에서는 `entity`로 자기 물체에 접근합니다. Inspector 회전은 도 단위지만 `entity.rotation`과 노드 애니메이션의 회전은 라디안입니다.

**Save and validate project**는 프로젝트 의존성과 Scripts 안 Ruby 문법을 검사합니다. 미완성 Ruby 파일도 검사 대상이므로 실행 전에 정리하세요. Run 중에 VS Code에서 Ruby 파일을 저장하면(**Ctrl+S**) 실행 중인 게임에 바로 다시 읽어 들입니다(핫 리로드). 메서드 정의는 새 코드로 바뀌고, 이미 만들어진 객체와 인스턴스 변수(점수·상태 등)는 그대로 유지됩니다. `configure_graphics`도 다시 실행되어 그래픽 설정이 바로 반영됩니다. 저장한 코드에 문법 오류가 있으면 이전 코드로 계속 실행하고 Console에 오류를 보여 줍니다. `start`는 다시 호출하지 않으므로 초기화 코드를 바꿨다면 **Stop → Run**하세요.

## 13. 미리보기·Run·Pause·Step

| 상태/명령 | 동작 |
|---|---|
| 편집 미리보기 | 장면·재질·조명 확인. 일반 게임 start/update·물리·오디오·게임 UI 실행 안 함 |
| View → Game UI preview (Ctrl+U) | Run 없이 게임 UI(`ui.label` / `button` / `progress` …)를 편집 화면 위에 표시. 스크립트는 장면 복사본에서 돌고, 물리·소리·장면 이동은 무시하며, 저장은 임시 폴더에 함. 스크립트를 저장하거나 장면을 고치면 다시 그림 |
| Run | 저장과 사전 검사 후 같은 Viewport에서 정식 게임 실행 |
| Stop | 실행 종료 후 원래 편집 장면 복원 |
| 실행 중 ESC | 실행 종료. 드래그 중 ESC는 기즈모 취소 |
| Run → Pause / resume | 시뮬레이션 정지/재개 |
| Run → Advance one frame | 정지 상태에서 시뮬레이션 한 틱 진행 |
| Run → Keep transforms from Run... (Ctrl+K) | Run 중에 누르면 그 순간 편집 장면과 위치·회전·크기가 다른 물체를 기억. Stop 후 목록에서 체크한 물체만 그 자리로 옮김(Undo 한 번으로 되돌림). 물리로 쌓은 더미, Run 중 맞춘 위치를 장면에 남길 때 사용. Run 중 생긴 물체(spawn)와 다른 장면으로 넘어간 경우는 제외 |
| Run → Retry preview | 처리 가능한 미리보기 실패 이후 다시 시작 |

Run은 편집 장면의 복사본을 사용합니다. 실행 중 이동·물리·생성·삭제를 원본 배치에 저장하지 않습니다. 장면·에셋 편집은 실행 중 잠깁니다. Ruby 파일은 실행 중에도 VS Code에서 고쳐서 저장하면 바로 적용됩니다(12장 핫 리로드).

Step의 게임 틱은 1/60초입니다. 물리 내부 고정 스텝은 별도로 1/120초입니다. 비동기 Ruby 틱이 pending이면 먼저 완료된 뒤 정지 상태가 표시됩니다. Pause 중에도 렌더링은 계속될 수 있습니다.

## 14. 래스터·RT·해상도 설정

### 게임 시작 설정

Project 목록에서 `Scripts/Engine.rb`를 열고 `configure_graphics`에 값을 둡니다.

```ruby
def configure_graphics
  graphics.renderer = :raster # 독립 RT 게임은 :rt
  graphics.resolution = [2560, 1440]
  graphics.ssao = true
  graphics.gtao = true
  graphics.ssr = true
  graphics.taa = true
  graphics.bloom = true
  graphics.bloom_strength = 0.09
  graphics.fog = true
  graphics.fog_density = 0.0008
  graphics.fog_start = 6.0
  graphics.auto_exposure = true
  graphics.exposure = -0.3
end
```

이 값은 예시이며 모든 장면의 권장값이나 목표 FPS를 보장하는 프리셋이 아닙니다. `graphics.resolution = :window`(새 프로젝트 기본값)는 렌더 해상도를 게임 창이나 에디터 Viewport 크기에 맞춥니다. 4K 모니터의 전체 화면이면 4K로 그립니다. 고정하려면 `[1920, 1080]`처럼 각 축 64~8192 범위의 숫자를 지정하고, 결과 화면은 Viewport 크기에 맞춰 늘이거나 줄여 표시합니다. 예전 기본값 `[1920, 1080]`을 4K 화면에서 쓰면 해상도를 낮춘 게임처럼 흐리게 보입니다. RT에서 DLSS를 켜면 실제 경로 추적 해상도는 이 값보다 낮고(Quality는 약 67%), DLSS가 이 해상도로 키웁니다.

### 편집 화면 렌더러

**Graphics 패널의 Viewport preview** 또는 **View → DLSS 4.5 / standalone RT → Viewport preview**에서 선택합니다.

| 선택 | 동작 |
|---|---|
| Project renderer | Engine.rb의 렌더러 설정을 따라 미리보기 |
| Basic raster | 편집용 래스터. Graphics 패널의 **Preview: Final quality**가 켜져 있으면(기본) AO·SSR·TAA·Bloom·Fog·산란을 게임과 같게 그리고, 끄면 이 효과를 생략해 가볍게 그림 |
| Ray tracing | 편집 Viewport만 독립 RT로 확인 |

**이 선택은 Run의 렌더러나 Engine.rb를 바꾸지 않습니다.** 게임을 RT로 실행하려면 Engine.rb에서 `graphics.renderer = :rt`로 저장한 뒤 Run합니다. 래스터로 시작한 Run에 DLSS를 추가하려면 Stop 후 RT 설정으로 다시 Run하세요.

현재 편집 미리보기에는 별도의 낮은 FPS 제한을 추가하지 않습니다. Final quality를 끈 Basic raster의 품질 차이는 렌더 기능 생략 때문입니다.

### 그래픽 프리셋

그래픽 품질은 엔진이 정합니다(Unity의 Quality 설정처럼 바꿀 수는 있지만, 직접 바꾸지 않는 것을 권장합니다). 새 프로젝트의 `configure_graphics`에는 `graphics.preset = :auto` 한 줄과 장면 분위기 몇 줄(물리 하늘·시각·태양 방향·위도·연무·구름·노출)만 있습니다.

- `:auto`(권장)는 이 PC의 GPU로 프리셋을 고릅니다: RTX 40/50(10 GiB 이상) `:ultra`, RTX 20/30·Radeon·Arc 등 `:high`, 전용 메모리 6 GiB 미만 `:medium`, 내장 그래픽과 D3D12 feature level 12_0이 없는 GPU(D3D11 renderer로 실행) `:low`. `graphics.auto_quality`도 켭니다. 게임을 받은 사람의 PC에서 다시 고르므로, 같은 게임이 PC마다 알맞은 품질로 실행됩니다.
- 모든 프리셋은 먼저 **Engine999 표준 그래픽**(옛 템플릿에 줄마다 적혀 있던 값: 물리 하늘, RT 자동 노출과 약한 색 보정, 안개, 블룸 등)을 적용하고 그 위에 품질 값을 씁니다. 그래서 다른 줄이 없어도 화면이 완성되어 있습니다.
- 장면 분위기 줄 `graphics.sky / time_of_day / sun_azimuth / latitude / sky_haze / clouds`는 Raster와 RT에 함께 적용됩니다. 노출은 렌더러마다 다르므로 `graphics.raster.exposure`와 `graphics.rt.exposure`가 따로 있습니다.
- 세부 옵션(약 140개)은 `Docs/GraphicsReference.md`에 표준 값·범위·켜는 법과 함께 있습니다. 바꿀 줄만 복사해 preset 줄 **아래**에 붙이면 우선합니다(위에 두면 preset이 덮어씀). auto_quality는 그 값보다 품질을 올리지 않습니다.
- 예전 프로젝트처럼 모든 옵션이 한 줄씩 적힌 스크립트도 그대로 동작합니다. 기존 `Engine.rb`는 자동으로 바뀌지 않습니다.
- 다른 사양의 PC를 흉내 내려면 환경 변수 `E999_FORCE_HARDWARE_TIER=0..4`(0 high, 1 mid, 2 low, 3 integrated, 4 legacy)을 두고 에디터를 켜세요. D3D11 renderer를 보려면 `E999_GRAPHICS_API=d3d11`을 두세요.

| 프리셋 | 렌더러 | 조명 | 내용 |
|---|---|---|---|
| `:ultra` | RT | 모두 실시간 | 경로 추적 3회 반사, ReSTIR DI/GI, NRD + DLSS Ray Reconstruction(노이즈 제거), 고급 유리, 유체. 물리는 별도(익스트림 프리셋은 기획 중) |
| `:high` | 래스터 | 구운 조명 | GTAO 32·SSR 72·TAA·Bloom·로컬 그림자·투과 등 모든 래스터 옵션 켬, 실시간 GI 없음 |
| `:medium` | 래스터 | 구운 조명 | AO 16·SSR 48·반해상도 안개 |
| `:low` | 래스터 | 구운 조명 | GTAO·SSR·Bloom·투과·로컬 그림자 끔 |

```ruby
def configure_graphics
  graphics.preset = :high
  graphics.raster.ssr = false # 프리셋 뒤 개별 변경
end
```

`graphics.rt` 그룹 값도 `:ultra` 외 프리셋에서 함께 정해지므로 RT로 바꿔 실행해도 같은 등급이 유지됩니다. 지원 값은 `:auto`, `:ultra`, `:high`, `:medium`, `:low`입니다.

### Graphics 패널

**View → Graphics** 패널은 Viewport 옆에 붙어 있고 DLSS 패널과 같은 탭 묶음입니다. 값을 바꾸면 미리보기와 실행 중인 게임에 바로 적용되고 `Scripts/Engine.rb`에도 **바로 저장**됩니다. 체크박스는 누르는 순간, 숫자 칸은 **Enter**를 누르거나 칸을 벗어날 때 저장합니다(화살표·휠로 바꾸는 동안은 미리보기만 바뀜). 값이 그대로면 파일을 다시 쓰지 않습니다.

- **Viewport preview**: 편집 미리보기를 프로젝트 렌더러 / 래스터 / RT로 바꿉니다(DLSS 패널의 같은 항목과 연동, Run과 Engine.rb는 바꾸지 않음).
- **Quality**: Auto(권장)·Ultra·High·Medium·Low. 고르는 즉시 Engine.rb의 `graphics.preset` 줄을 바꿉니다(실행 중이면 바로 다시 읽음, 옆의 Apply는 같은 값을 다시 쓸 때). 아래 줄에 이 PC의 등급과 Auto가 고르는 품질이 보입니다. preset 줄이 없는 예전 스크립트에서 Ultra~Low는 그 값을 옵션 줄과 `graphics.use_rt` 줄에 쓰고, Auto는 preset 줄을 맨 위에 넣습니다(아래 옵션 줄이 계속 우선).
- **Preview: Final quality**: 편집 미리보기를 게임과 같은 최종 품질로 그립니다.
- **Scene look**: 물리 하늘(시각·태양 방향 0..360도·구름·연무, 두 렌더러 공통)·Raster 노출·RT 노출(-10..10 EV, 자동 노출 보정값)·블룸 세기·안개 밀도·HDRI. 게임마다 정하는 값이라 자유롭게 바꿉니다.
- **Baked lighting**: High·Medium·Low가 쓰는 구운 조명(Bake lighting 버튼, 구운 조명 노출, 프로브 간격).
- **Advanced (not recommended)**: 기본으로 접혀 있습니다. 펼치면 경고와 함께 반사·AO·블룸/안개 켜기·빛줄기·로컬 그림자·환경광·태양광·구운 조명 사용, RT의 GI·반사 횟수(1..8)·ReSTIR DI/GI·SHaRC·Ray Reconstruction·NRD·누적·고급 유리·볼륨·자동 노출·태양/하늘 밝기(0..100)가 보입니다. preset 값을 모든 PC에서 덮어쓰므로 권장하지 않습니다. **All RT / DLSS options…**는 나머지 모든 RT 옵션이 있는 DLSS 패널을 엽니다.
- 패널이 좁으면 이름이 값 위로 내려가고 긴 체크박스 설명은 끝이 잘립니다(마우스를 올리면 전체 설명). 옆으로 스크롤하지 않습니다.
- 저장 위치: Raster 항목은 `graphics.raster.*`, Ray tracing 항목은 `graphics.rt.*`, 물리 하늘은 `graphics.time_of_day` 같은 공통 줄(없으면 두 렌더러 줄 모두), HDRI는 두 줄 모두, 블룸·안개는 지금 화면에 보이는 렌더러 쪽 줄에 씁니다. 줄이 없으면 `configure_graphics` 끝에 추가합니다. Probe spacing은 에디터 설정이라 파일에 쓰지 않습니다.

### 구운 조명(Baked lighting)

하이·미디움·로우 프리셋은 실시간 GI 대신 미리 구운 간접광을 씁니다.

1. 장면을 배치한 뒤 Graphics 패널의 **Bake lighting**을 누릅니다. DXR 1.1 GPU에서 경로 추적기로 프로브마다 빛을 모아 `Lighting/<장면>.e999light`에 저장합니다. 갤러리는 약 1~2초, 9000개 부품의 큰 레벨(Zero Day)은 약 3~4분 걸립니다. 굽는 동안에도 편집할 수 있지만 뷰포트가 느려집니다(Zero Day 약 30 FPS). 텍스처가 아직 로딩 중이면 다 올라온 뒤에 시작합니다(덜 올라온 재질은 흰색으로 구워지기 때문). Run을 누르면 굽기가 멈추고, Stop으로 돌아오면 자동 굽기가 다시 시작합니다. 구운 뒤 모델을 옮기거나 장면이 커져서 구운 범위가 장면을 다 덮지 못하면, 에디터가 장면을 열 때 한 번 다시 굽습니다. 다시 굽기 전에는 범위 밖의 표면이 가장 가까운 프로브의 빛을 씁니다.

**Project > Rebuild all (textures, baked lighting)** 은 에디터가 프로젝트용으로 만든 파일을 지우고 다시 만듭니다. 대상은 이미지 옆의 압축 텍스처(`*.srgb.bc7.dds`, `*.linear.bc7.dds`)와 `Lighting/*.e999light`입니다. 이미지·모델·장면·스크립트는 건드리지 않습니다. Engine999를 새 버전으로 업데이트한 뒤 프로젝트를 처음 열 때도 한 번 저절로 실행됩니다(프로젝트 폴더의 `.e999build`에 마지막으로 다시 만든 버전이 적혀 있음). 큰 레벨은 텍스처 압축과 굽기에 몇 분 걸립니다(Zero Day 굽기 약 3분).
2. 결과 파일은 RT가 없는 GPU에서도 래스터가 그대로 사용하며 게임 배포에 포함됩니다.
3. 조명·벽·큰 물체를 옮기면 다시 굽습니다. 움직이는 물체와 시간 변화는 구운 값에 반영되지 않습니다.
4. 프로젝트가 래스터(High·Medium·Low)로 실행되는데 이 장면의 구운 파일이 아직 없으면, 편집 미리보기가 장면을 열 때 **한 번 자동으로 굽습니다**(DXR GPU). 굽지 않은 래스터는 실내도 열린 하늘빛으로 비춰 파랗고 하얗게 뜨기 때문입니다. 이미 파일이 있으면 자동으로 다시 굽지 않습니다. 굽기 전 Run의 래스터 화면은 여전히 하얗게 뜹니다.

| 항목 | 범위 | 설명 |
|---|---|---|
| `graphics.raster.baked_lighting` | true/false | 구운 파일이 있으면 환경광 대신 사용. 없으면 환경광 |
| `graphics.raster.baked_exposure` | -10..10 EV (기본 0.0) | 구운 조명이 적용 중일 때 `exposure` 대신 쓰는 노출(`auto_exposure = false`일 때). 구운 실내광은 물리적으로 어두워 RT와 같은 값이 비슷한 밝기 |
| Probe spacing (패널) | 0.25..16 m (기본 2) | 프로브 간격. 작을수록 정밀하지만 굽는 시간이 늘어남. 방 높이처럼 얇은 축은 간격을 자동으로 줄여 최소 4칸으로 나눔(바닥·중간·천장 빛 구분) |

구운 조명은 환경 반사도 함께 가려 실내 벽·바닥이 하늘빛으로 뿌옇게 뜨지 않게 합니다.

### 저장 후 미리보기 반영

Engine.rb의 직접적인 그래픽 설정을 저장하면 미리보기가 다시 읽습니다. 외부 변경도 감지하며 해상도·렌더러 변경은 리소스 재구성 때문에 잠깐 멈출 수 있습니다. 오류면 마지막 정상 설정을 유지합니다.

미리보기는 그래픽 대입을 구문 분석하고 게임 코드를 실행하지 않습니다. bool·숫자·symbol·배열·숫자 산술을 사용하는 설정은 읽지만 함수 호출·변수·조건부 계산으로 만든 설정은 같은 방식으로 미리 계산하지 못할 수 있습니다. 동적 설정은 Run에서 확인하세요.

### 래스터 그래픽 설정 항목

| Ruby graphics 항목 | 용도 |
|---|---|
| ssao / gtao | 화면 공간 주변광 가림과 GTAO 경로 |
| ssr | 화면 공간 반사 |
| taa | 시간적 안티앨리어싱 |
| bloom / bloom_strength | 밝은 부분 번짐과 세기 |
| fog / fog_density / fog_start | 안개 활성화·밀도·시작 거리 |
| dynamic_probe | 동적 반사 프로브 사용 |
| auto_exposure / exposure | 자동 노출·노출 조절 |
| environment / sun | 환경과 태양 설정 |
| vsync | 수직 동기화 |
| renderer / resolution / width / height | 렌더 경로·해상도 |
| auto_quality / target_fps | GPU 사양에 맞춰 시작하고, Run에서 GPU가 목표 FPS(20..240, 기본 60)를 못 맞추면 품질을 자동으로 낮춤. 에디터 미리보기는 해상도만 조절 (아래 참고) |

### 자동 품질 (auto_quality)

`graphics.auto_quality = true`(새 프로젝트 기본값)이면 Run 중에 GPU 프레임 시간을 재서, `graphics.target_fps`보다 10% 넘게 느린 상태가 1.5초 이어질 때 품질을 한 단계 낮춥니다. 목표의 65% 이하로 빠른 상태가 6초 이어지면 한 단계 다시 올립니다. 스크립트에 적은 값보다 높아지지는 않으며, 올린 직후 10초 안에 다시 느려지면 그 단계에 머뭅니다. 단계가 바뀌면 상태 줄과 세션 로그에 `Auto quality level N`이 남습니다.

| 단계 | RT | Raster |
|---|---|---|
| 1 | DLSS Balanced (DLSS가 없으면 렌더 해상도 85%) | SSR 48 단계, AO 16 샘플, 절반 해상도 안개, 동적 프로브 끔 |
| 2 | DLSS Performance (70%) | 렌더 해상도 85% |
| 3 | bounces 최대 2, ReSTIR PT·advanced volume 끔 | SSR·태양/로컬 산란 끔 |
| 4 | DLSS Ultra Performance (50%) | 렌더 해상도 70% |
| 5 | bounces 1, ReSTIR GI·moving GI spatial 끔 | 렌더 해상도 60%, AO·투과 끔 |

- 시작 단계는 GPU 사양(hardware tier)으로 정합니다. 그 뒤로는 측정값에 따라 오르내립니다.

| Hardware tier | 기준 | RT 시작 | Raster 시작 |
|---|---|---|---|
| high | RTX 40 / 50 (Ada 이후), 전용 메모리 10 GiB 이상 | 0 | 0 |
| mid | 그 밖의 외장 GPU, 6 GiB 이상 (RTX 20 / 30, Radeon, Arc, RTX 4060) | 1 | 0 |
| low | 외장 GPU, 6 GiB 미만 (GTX 16, RTX 3050 4 GB) | 3 | 1 |
| integrated | Intel / AMD 내장 그래픽 또는 2 GiB 미만 | 5 | 2 |
| legacy | D3D12 feature level 12_0이 없는 GPU (Kepler GTX 600 / 700, Haswell·Broadwell 내장, GCN 1.0). D3D11 renderer로 실행 | - | 3 |

- DLSS가 없는 GPU의 RT는 최소 1단계에서 시작합니다.
- CPU가 병목일 때(GPU 시간이 프레임 시간보다 한참 짧을 때)는 화질을 낮춰도 빨라지지 않으므로 낮추지 않습니다.
- 에디터 미리보기에서는 장면 설정은 그대로 두고 미리보기 렌더 해상도만 조절합니다(100/85/70/60/50%). 미리보기 시작 단계는 high·mid 0, low 1, integrated 2, legacy 3입니다.
- Performance 패널에 hardware tier, 현재 단계, render scale이 표시되고, 세션 로그 처음에 `Hardware tier: …` 줄이 남습니다.
- 기존 프로젝트는 이 줄이 없으면 꺼진 상태(false)로 동작합니다.

에디터 미리보기는 auto_quality와 상관없이 Engine999 창이 앞에 있을 때 120 fps, 다른 프로그램이 앞에 있을 때 30 fps로 제한됩니다(전에는 제한이 없어 약한 GPU나 노트북이 항상 100%로 돌았습니다). Run과 내보낸 게임은 이 제한을 받지 않습니다.

이것들은 범용 Inspector 항목이 아니라 스크립트 설정입니다. RT는 래스터의 GTAO·SSR·TAA 결과를 빛 계산 입력으로 사용하지 않습니다. 재질의 투명도 등 모델 데이터도 해당 렌더러 지원 범위에 맞춰 준비해야 합니다.

## 15. DLSS와 모든 RT 조절 항목

**View → DLSS 4.5 / standalone RT**를 엽니다. 패널이 길기 때문에 아래로 스크롤하세요. 체크와 숫자는 RT 미리보기/RT 실행에 반영됩니다. 지원 여부는 실제 GPU·드라이버 검사 결과를 따릅니다.

### DLSS

| 화면 항목 | 선택과 의미 |
|---|---|
| Super resolution quality | Off / Native, DLAA, Quality, Balanced, Performance, Ultra Performance |
| SR model | Transformer 4.5 (M/L) 또는 Legacy CNN (F) |
| Frame generation | Off / 1x, 2x, 3x, 4x |
| Ray Reconstruction | DLSS의 RT 신호 복원. DLAA/SR 품질 선택 필요 |
| NRD denoiser | NRD RELAX diffuse/specular 노이즈 제거 |

RR와 NRD는 하나를 선택합니다. GUI에서 하나를 켜면 다른 하나를 끕니다. SR 모델 선택과 RR 모델은 별개입니다. DLSS 5는 포함하지 않습니다.

**프레임 생성은 Run에서만 활성화하며 미리보기에서는 OFF**입니다. 미리보기 중에도 Run용 배수 선택값은 유지합니다. 미지원 GPU·너무 작은 표시 영역·비활성 창 등의 조건에서는 실제 활성화가 달라질 수 있습니다. 패널 상태를 확인하세요.

### 조명·경로·지오메트리

| 화면 항목 | 사용 효과/조건 |
|---|---|
| ReSTIR DI | RTXDI 직접광 재사용 |
| ReSTIR GI | 거친 표면 간접광 재사용 |
| ReGIR | 카메라 중심 조명 격자로 DI 후보 준비 |
| ReSTIR PT | 간접 경로 재사용. 별도 GI 재사용보다 우선, path depth 1에서는 간접 경로 없음 |
| Mega Geometry | 정적 메시의 NVIDIA native 클러스터 가속구조. 지원 GPU/드라이버 필요 |
| RT GI | 간접광 사용 |
| RT denoise | 기존 깊이/법선 기반 RT 필터. NRD/RR와 구분 |
| RT path depth | 경로 깊이 1~8 |

캐릭터 GPU skin/morph와 변형 가속구조 갱신도 독립 RT에서 지원합니다. 캐릭터마다 Mega Geometry를 켜는 방식이 아니라 변형체는 일반 dynamic BLAS를 사용합니다. 전용 피부·strand hair RT 셰이딩 전체를 제공하는 것은 아닙니다.

### 카메라와 후처리

| 항목 | 범위/조절 방법 |
|---|---|
| RT DOF | 렌즈 기반 초점 밖 흐림 활성화 |
| Focus distance | 0.01~10000, 카메라 앞 초점 평면 거리 |
| Lens radius | 0~1, 0은 핀홀. 값이 커질수록 초점 밖 흐림 증가 |
| Motion blur | 이동 벡터 기반 HDR 후처리 |
| Shutter / frame | 0~1, 프레임 이동 중 사용할 노출 비율 |
| Bloom | HDR 밝은 부분 번짐 |
| Bloom strength | 0~2, 번짐 세기 |

DOF 때문에 전체 화면이 흐리면 먼저 DOF를 끄고 초점 거리를 확인하세요. 모션 블러는 시간별 지오메트리를 추적하는 셔터 적분 방식이 아닙니다.

### 안개·볼륨·유리

| 항목 | 범위/역할 |
|---|---|
| Fog | RT 안개 활성화 |
| Fog extinction | 0~1, 안개 밀도/감쇠 계수 |
| Fog start | 0~10000, 안개 시작 거리 |
| Advanced volume | 불균일 밀도·HG 산란. Fog도 켜야 적용 |
| Height falloff | 0~2, 높이별 밀도 감소 |
| Density noise | 0~1, 밀도 불균일 정도 |
| HG anisotropy | -0.9~0.9, 산란 방향성 |
| Volume depth | 1~4, 제한적인 산란 깊이 |
| Advanced glass | 거친 유전체 굴절·색 흡수·투과 그림자 |
| IOR dispersion | 0~0.05, 선택적인 RGB 색 분산 |

Advanced glass는 기존 유리 재질의 계산을 바꿉니다. 일반 불투명 모델을 체크 하나로 유리 모델로 만드는 버튼은 아닙니다. 그림자 투과는 직선 광선 근사이며 굴절한 그림자 caustic solver는 아닙니다.

### 저장과 작동 확인

**Save selected options to Engine.rb**를 눌러 시작 옵션을 저장합니다. 열린 파일을 먼저 저장하고 configure_graphics를 갱신하며 기존 게임 update 코드는 유지합니다. **renderer는 Engine.rb에서 직접 지정**합니다.

패널 아래에는 내부/출력 해상도, 실제 SR 상태, 지원 FG 배수, 렌더 프레임·SDK 표시 프레임, NRD dispatches·PT stages·ReGIR builds·Native MegaGeometry clusters가 표시됩니다. 체크 여부만 보고 모든 기능이 지원된다고 판단하지 말고 오류/상태를 함께 확인하세요.

처음 비교할 때는 FG OFF, DOF OFF, Motion blur OFF로 시작하고 한 옵션씩 바꾸세요. ReSTIR PT는 입력 픽셀당 큰 재사용 버퍼를 쓰므로 VRAM이 부족하면 DLSS 입력 해상도를 낮추거나 PT를 끄고 비교합니다.

## 16. 캐릭터·모션 실험실

**View → Character / motion laboratory**를 엽니다.

1. 장면의 캐릭터를 선택하거나 Assets의 모델을 미리봅니다.
2. **Inspect selected character**로 뼈·클립·표정 정보를 읽습니다.
3. Character와 Clip을 고릅니다.
4. **Play clip**으로 재생하고 **Stop / bind pose**로 기본 자세로 돌아갑니다.
5. **Playback rate**로 속도(0은 정지), **Seek seconds**로 시점을 바꿉니다.
6. 표정 목록과 **Expression weight**로 shape key를 확인합니다.
7. Material과 **Shading profile**에서 Generic / Skin / Eye / Hair 및 Skin scattering / Eye wetness / Hair anisotropy를 시험합니다.
8. **Copy settings as Ruby**로 복사해 객체 스크립트의 start에 붙이고 저장합니다.

실험실 설정은 임시입니다. 화면에서 바꾼 것만으로 게임 시작 설정이 영구 저장되지 않습니다. 재질 프로필은 기본 래스터 캐릭터 표현용이며 독립 RT의 전용 피부/머리카락 모델과 동일하다고 가정하지 마세요.

### 캐릭터 생성기

Assets 패널의 **New character...**로 `Assets/Characters/<이름>.e999body`를 만들면 캐릭터 생성기 창이 열립니다. 새 캐릭터는 이상형 프리셋(Ideal feminine)에서 시작합니다. 기존 `.e999body`는 더블클릭으로 엽니다.

- 왼쪽 목록이 항목별 페이지입니다: Skeleton, Proportions, Torso, Arms, Legs, Hands & feet, Face, Materials, Parts, Presets.
- 슬라이더 범위는 팀이 정한 예술적 한계입니다. **Average**는 측정된 인구 평균으로 되돌립니다. 평균은 해부학적으로 어색하지 않은지 확인하는 참고값이고, 목표 외형은 프리셋에서 시작합니다.
- 오른쪽 **3D** 탭은 값으로 만든 실제 몸을 보여 줍니다(드래그로 회전, 휠로 확대, 더블클릭으로 정면). **Skeleton** 탭은 골격 정면·측면도입니다.
- 몸은 해부학 덩어리(갈비뼈, 복부, 골반, 둔근, 삼각근, 팔다리 근육, 손, 발, 두개골, 턱, 광대, 코, 입술, 귀, 눈꺼풀)를 골격에 놓고 부드럽게 합쳐 만듭니다. 슬라이더가 덩어리를 바꾸므로 morph target을 쓰지 않습니다(체형은 내보낼 때 굳혀 집니다).
- 스키닝은 정점마다 최대 4개 뼈이며, 손가락은 서로 섞이지 않고 척추는 부드럽게 휘도록 뼈 두께에 맞춰 섞습니다.
- **Face**: 얼굴 폭, 턱, 턱끝, 광대, 눈썹뼈, 눈 크기·간격, 코 길이·폭·콧대, 입술, 입 폭, 귀(Farkas 얼굴 비율 기준).
- **Materials**: 피부 톤과 언더톤, 피부 거칠기, subsurface, 머리카락 광택, 홍채·머리카락·입술 색.
- **Parts**: 슬롯별 기본 파츠(Hair: Buzz/Short/Bob/Long, Top: Tank/T-shirt/Long sleeve, Bottom: Shorts/Pants, Feet: Shoes, Hands: Gloves)와 색. 옷은 몸 위에 덮는 껍질이고, 옷 아래 몸은 내보낼 때 잘라 내서 뚫고 나오지 않습니다. 같은 골격으로 만든 `.E999` 파일 파츠와 **Custom .E999** 베이스 몸도 쓸 수 있으며 현재 비율에 맞춰 늘어납니다(커스텀 베이스는 길이 비율만 따르고, 둘레·얼굴 값은 생성된 몸에만 적용됩니다).
- **Presets**: 기본 프리셋(이상형 여성/남성, 근육형, 슬림, 8등신 스타일, 평균 Reference)과 `Assets/Characters/Presets`의 프로젝트 프리셋. **Apply**, **Save current as preset...**, 선택한 프리셋 쪽으로 섞는 **Blend** 슬라이더, 현재 값 주변으로 흔드는 **Randomize**(키와 재질은 유지).
- **Export model**은 몸, 눈, 입술, 머리카락, 옷을 하나의 스킨 모델 `Assets/Characters/<이름>.E999`로 굽습니다. 해상도는 위쪽 목록에서 고릅니다(Game 6 mm, Hero 4 mm, Low 9 mm).
- **Export for Blender**는 `Blender/<이름>.glb`를 씁니다(Assets 밖이라 게임에 들어가지 않음). Blender에서 다듬거나 같은 골격으로 옷을 만든 뒤 E999Converter로 `.E999`로 바꿔 Parts에 연결합니다.
- 골격은 실제 해부학 기준입니다: 척추 24마디, 쇄골·견갑골, 팔·허벅지 비틀림 보조뼈, 손허리뼈와 손가락 마디, 발허리뼈와 발가락 마디(총 129개).
  - 관절 위치는 신체 분절 비율(Drillis & Contini 1966, Winter 2009)로 계산합니다.
  - 관절 종류와 가동 범위는 AAOS 임상 정상값을 씁니다. 척추는 마디별 값(White & Panjabi 1990)을 씁니다.
- Skeleton 페이지나 Skeleton 탭에서 관절을 누르면 관절 종류, 가동 범위, 근거 자료가 보입니다. 몸의 오른쪽(+X)이 정면 그림의 왼쪽에 보입니다.
- **Save**는 값, 색, 파츠를 `.e999body`(버전 2, 버전 1 파일도 읽음)에 저장합니다.
- 생성된 몸은 절차적 베이스입니다. 상업 캐릭터 수준의 얼굴과 몸선은 Blender에서 다듬은 커스텀 베이스로 올리는 것을 전제로 합니다.
- `.e999body`는 개발용 파일입니다. 게임에는 내보낸 모델만 들어갑니다.

## 17. 애니메이션 제작 도구

**View → Animation authoring**를 엽니다. 기존 리그에 클립·키프레임을 만드는 도구이며 모델링·리깅·스키닝은 Blender에서 준비합니다.

### 키프레임 만들기

1. Scene objects에서 스켈레탈 모델을 선택합니다.
2. **Load selected character**를 누릅니다.
3. **Clip / Track / Bone / Channel**로 대상을 고릅니다.
4. **New / duplicate clip**으로 새 클립을 만들거나 복제합니다.
5. 시간 슬라이더와 Time으로 시점을 잡습니다. 시간은 초 단위입니다.
6. **Add key / new track**으로 키를 만듭니다.
7. 키 표에서 시간과 값을 수정하고 **Apply key edits**를 누릅니다. **Delete selected key rows**로 키를 삭제한 후에도 Apply가 필요합니다.
8. **Preview draft at time / Play draft clip**으로 확인합니다.
9. **Undo draft / Redo draft**로 초안 편집을 되돌립니다.

**Delete clip**으로 클립을 삭제합니다. 해당 이름을 쓰는 게임 스크립트도 수정해야 합니다. Position/Scale은 XYZ, Rotation은 정규화된 quaternion XYZW, Morph는 최대 12개 가중치입니다. 회전 표는 Inspector의 도 단위 Euler 입력과 다르므로 익숙하지 않은 모션은 Blender에서 제작한 클립부터 사용하는 편이 쉽습니다.

### 전환·블렌드·이벤트

Speed, Transition fade, Loop, Blend clip, Blend weight, Blend subtree를 지정합니다. **Add event / Delete selected event**로 이벤트 시간과 이름을 작성하고 **Keep clip transition / events**로 현재 클립 설정을 보관합니다. Footstep이라는 이벤트 이름만 넣는다고 발소리가 자동 연결되지는 않습니다.

### 저장과 게임 연결

**Save animation into model**은 E999에 클립을 저장하고 `.previous`와 `.motion.json` 제작 설정을 보관합니다. **Generate runtime Ruby script**는 선택 클립·전환·블렌드·이벤트를 실행할 Ruby 파일을 만듭니다. Inspector에서 캐릭터에 연결하세요. 이미 이동/전투 스크립트가 있다면 무조건 교체하지 말고 필요한 내용을 합칩니다.

Save all과 실행 전 저장에도 초안 처리가 포함됩니다. 적용 전 키 표가 남으면 Apply가 필요합니다. 외부 모델 변경과 충돌하면 다시 불러와야 합니다. Run/내보내기 중에는 제작 파일 변경을 잠급니다. 종료·프로젝트 전환에서도 미저장 초안을 확인하고 30초 복구 초안을 유지합니다.

현재 도구는 기본 키·클립·블렌드·이벤트 제작용입니다. Bezier 편집·모션캡처 정리·시각적인 상태 그래프 제작기는 없습니다.

## 18. 물리·게임 상태·소리·게임 UI

이 항목은 에디터 안에서 테스트할 수 있는 **Ruby 게임 기능**입니다. 모든 항목에 시각 제작 패널이 있는 것은 아닙니다. **File → New game systems test project…**에서 연결된 예제를 확인합니다.

### 물리와 충돌

Inspector의 Body에서 None / Static / Dynamic / Kinematic을 선택합니다. Static은 바닥·벽, Dynamic은 힘과 중력을 받는 물체, Kinematic은 스크립트로 움직이는 장치에 사용합니다. Mass/Friction/Restitution을 조절합니다. Collision layer와 Trigger도 여기서 고르며 프로젝트에 저장됩니다(어떤 레이어끼리 부딪힐지는 스크립트 `physics.collide_layers`).

일반 모델은 경계 상자 충돌을 기본으로 사용합니다. 정밀 정적 지형은 Ruby에서 `physics.body(entity.id, type: :static)` 다음 `physics.mesh(entity.id)`로 삼각형 충돌을 연결합니다. 정적 모델만 지원하며 동적 모델에는 상자·구·캡슐 같은 대리 형상을 사용합니다.

Ruby 기능에는 힘·충격·속도·이동·점프·순간 이동·중력, 캡슐 캐릭터, 접지·계단·경사 제한, ray/sphere 질의, 충돌 시작 콜백, 추적 카메라 벽 회피, 뼈 D6 joint/래그돌이 있습니다. PhysX는 NVIDIA CUDA GPU를 우선 사용하고, GPU를 사용할 수 없거나 초기화에 실패하면 **CPU PhysX로 자동 대체**합니다. 실행 중 이미 사용 중인 GPU 장면이 손상되면 조용히 CPU로 바꾸지 않고 오류를 보고합니다.

### 게임 상태 저장

`state`에 체력·인벤토리·위치 등 필요한 데이터를 넣고 `state.save`로 저장합니다. 모든 장면 상태를 자동 저장하지 않습니다. 슬롯 저장/로드/존재 확인/삭제와 백업 복구를 제공합니다.

저장 위치는 `%LOCALAPPDATA%/Engine999/Saves/<Game.id>/`입니다. 에디터 프로젝트 저장과 게임 세이브는 별개입니다. Stop 후 새 Run은 저장된 default 슬롯부터 읽으므로 시험 결과가 남아 있을 수 있습니다. 슬롯을 지우려면 해당 게임의 state API를 사용하세요.

### 소리

Assets Import로 WAV를 가져옵니다. Ruby의 `audio.play / update / stop / stop_all`로 재생하며 반복·음량·피치·위치를 지정합니다. 공간 음원은 mono WAV를 사용합니다. Pause에서는 재생도 정지하고 Stop/장면 전환에서 해제합니다. MP3/OGG와 고급 음향 차폐·반사·HRTF는 제공하지 않습니다.

### 게임 UI

Ruby의 `ui.panel / label / button / progress`로 HUD와 메뉴를 만듭니다. `text / visible / remove / clear / clicked?`로 갱신하고 입력을 받습니다. 기준 좌표는 1280×720이며 실제 창에 비율을 유지해 표시합니다. 게임 UI는 Qt 에디터 패널과 별개이고 Run에서 동작합니다.

현재 이미지·텍스트 입력·복잡한 스크롤/레이아웃·게임패드 포커스·시각 UI 제작기는 없습니다.

### 소품·문 애니메이션과 실행 생성

`animation.clip / load / play / stop / pause / resume`으로 노드 위치·회전·크기·색을 애니메이션합니다. `.e999anim`을 가져올 수도 있습니다. 물리 Dynamic 위치를 애니메이션으로 덮어쓰기보다 움직이는 장치는 Kinematic을 사용하세요.

`scene.spawn`으로 프리팹을 비동기 생성하고 ready? 이후 ID를 사용합니다. `scene.destroy`는 하위 트리를 제거합니다. 실행 생성·삭제는 편집 원본에 저장하지 않습니다.

## 19. 게임플레이와 캐릭터 기능

**New advanced gameplay test project**는 아래 공통 기능을 연결한 출발점입니다. 규칙과 효과는 Scripts에서 수정합니다.

| 분야 | 사용할 기능 |
|---|---|
| 이동 | 카메라 기준 이동, 가속·감속, 달리기·점프·회피, 캡슐 충돌 |
| 카메라 | look_at·follow·orbit, 벽 충돌 회피 |
| 전투 | 체력·스태미나·피해·무적 시간·쿨다운·사망 콜백 |
| 적 | 순찰·추적·공격·대기, 시야 질의·추적 기억 |
| 상호작용 | 거리/가림 검사, 한 번만 수집하는 물체 |
| 진행 | 아이템·퀘스트·보상·대화 선택·체크포인트 |
| 스켈레탈 | 클립 재생·속도·seek·전환·블렌드·부분 뼈 마스크·이벤트 |
| 표정 | morph·눈 깜빡임·입 모양, 음원 RMS 입 움직임·시간 지정 viseme |
| 보정 | 두 뼈 IK·발 접지·골반 보정·수평 root motion |
| 물리 자세 | 머리카락/옷 뼈 체인, GPU 래그돌·관절 한도·뼈 충격·복귀 |
| 캐릭터 재질 | 래스터 Generic/Skin/Eye/Hair 프로필 |

스켈레탈 모델은 Blender GLB에 리그·weights·inverse bind matrices·클립·필요한 shape key를 함께 내보냅니다. 애니메이션만 있는 GLB, 여러 skin을 한 파일로 가져오기, CUBICSPLINE은 현재 지원하지 않습니다. 곡선은 sampled LINEAR 키로 준비하세요.

머리카락/옷 물리는 **뼈 체인 기반**입니다. cloth 정점 전체나 strand 전체를 푸는 솔버가 아닙니다. 입 움직임은 자동 음소 인식이 아니고 자연스러운 일어서기는 실제 GetUp 클립이 필요합니다. 기본 마네킹은 기능 검증용입니다.

전투·대화·상태 머신·IK·이벤트 등의 전체 API 예제는 [Gameplay](Gameplay.md), [SkeletalAnimation](SkeletalAnimation.md), [GameSystems](GameSystems.md)를 사용합니다. 이 문서는 에디터 사용 흐름이고 해당 Ruby API의 모든 인자를 대체하지 않습니다.

## 20. 실행 오류와 상태 추적

### 실행 전 검사

**Project → Save and validate project**로 저장과 검사를 수행합니다. 스크립트 존재·Ruby 문법·모델과 텍스처 누락·장면과 프리팹 의존성을 검사합니다. Run과 게임 내보내기도 사전 검사를 수행합니다. 문법 통과가 게임 로직과 모든 GPU 기능의 정상 동작을 보장하지는 않습니다.

### 오류 위치 찾기

**Issues**에는 시각·단계·메시지가 표시됩니다. Ruby 파일/줄이 있는 항목을 더블클릭하면 해당 코드로 이동합니다. 자세한 내용은 툴팁과 Console에서 봅니다. **View → Copy selected issue**로 복사할 수 있습니다.

**View → Clear issue list**는 화면 목록만 지우고 세션 로그는 유지합니다. **View → Open session logs**로 로그 폴더를 엽니다. **Project → Export diagnostic report…**는 프로젝트·설정·최근 로그를 텍스트 보고서로 저장합니다. 친구에게 보낼 때는 포함된 로컬 경로와 출력 내용을 확인하세요.

처리 가능한 Ruby 오류·응답 정지·엔진 예외는 실행을 중단하고 편집으로 돌아갑니다. 미리보기 실패는 파일 수정/저장을 유지하고 **Retry preview**로 재시도합니다. 드라이버 충돌·프로세스 강제 종료 등 모든 실패를 복구하는 기능은 아닙니다.

### Runtime inspection

**View → Runtime inspection**에서 현재 실행 장면·시간·객체 위치와 스크립트 `debug.watch('이름', 값)`을 확인합니다. watch는 최대 128개이며 읽기 전용입니다. Pause/Advance one frame과 함께 사용하면 틱별 결과를 확인하기 좋습니다. Ruby 줄별 브레이크포인트와 임의 변수 편집은 없습니다.

## 21. 성능 분석

**View → Performance analysis**에서 Record를 켭니다. **Preview와 Run 모두 기록**하며 최종 게임 동작은 Run으로 측정하세요. 첫 30프레임과 Run의 Pause 프레임을 제외하고 최근 최대 1800프레임을 보관합니다. 요약 끝 줄에는 물리 통계가 나옵니다: 물리 한 step 시간(ms), body 수(GPU/CPU), 지금 맞닿아 있는 shape 쌍 수, joint 수, cloth 입자 수(그중 GPU에서 계산하는 수).

| 표시/버튼 | 의미 |
|---|---|
| Average FPS / frame ms | 실제 렌더 프레임의 평균 |
| 1% low | 느린 1% 프레임 시간 평균을 FPS로 환산. 100샘플부터 표시 |
| 그래프 | 최근 프레임 시간 변화. 4.17ms/8.33ms는 240/120FPS 기준선 |
| GPU pass 표 | 래스터 패스별 평균·비중. 독립 RT는 전체 GPU 시간 |
| SDK presentation FPS | DLSS SDK 표시 기록 기준. 실제 렌더 FPS와 구분 |
| Capture baseline | 현재 GPU 패스 평균을 비교 기준으로 저장 |
| Baseline delta | 기준 대비 시간 변화 |
| Clear | 표본 초기화 |
| Export CSV | 프레임별 원본 시간과 표시 기록 내보내기 |

렌더러·해상도·Preview/Run을 바꾸면 표본과 기준을 초기화합니다. 측정 조건을 같게 하고 예열 뒤 같은 카메라 움직임으로 비교하세요. CPU와 GPU 시간을 더하지 않습니다. GPU 시간은 완료된 과거 프레임 결과라 지연될 수 있습니다.

FG 4x를 골랐다고 렌더 FPS에 4를 곱하지 않습니다. SDK presentation은 별도 기록이며 모니터 주사율이나 입력 반응성과 같지 않습니다. 에디터·스크립트·Present 비용도 프레임 시간에 포함되므로 단독 게임 EXE도 따로 확인하세요.

패널을 닫거나 Record를 끄면 도구가 켰던 GPU profiling을 해제합니다. 스크립트에서 별도로 켠 profiling은 유지합니다.

## 22. 게임·에디터 배포

### 게임만 전달

1. Stop하고 **Save and validate project**를 실행합니다.
2. **Project → Export game as one EXE…**를 선택합니다.
3. 프로젝트 폴더 바깥에 `MyGame.exe`를 저장합니다.
4. 다른 폴더/PC에서 실행해 확인하고 친구에게 전달합니다.

엔진·스크립트·프로젝트 리소스·Ruby·셰이더·필수 런타임과 PhysX GPU DLL을 묶습니다. **Editor·Qt·C++ 소스·SDK는 게임에 포함하지 않습니다.** 외부에서 별도로 추가한 모든 플러그인이나 Ruby gem 의존성을 자동으로 찾아 묶는 것은 아닙니다.

EXE 하나로 배포하지만 첫 실행은 `%TEMP%/Engine999/Games/<패키지 해시>`에 필요한 파일을 추출합니다. 다음 실행은 검사 후 재사용합니다. 디스크 여유 공간이 필요하며 게임 세이브는 이 임시 캐시 대신 Game.id의 별도 저장 위치를 사용합니다.

업데이트는 프로젝트를 수정하고 EXE를 다시 내보내 전달합니다. 기존 출시 게임의 Game.id는 유지하세요. 자동 업데이트·설치 프로그램·서명·스크립트 암호화는 제공하지 않습니다.

### 같이 개발할 친구에게 전달

**Project → Export editor development kit…**로 `EngineStudio.zip`을 만듭니다. 친구는 전체 압축을 풀고 Editor.exe를 실행합니다. Qt/Ruby/엔진/런타임/셰이더/예제/Docs가 포함되며 개발 SDK 설치는 필요하지 않습니다.

같은 창에서 파일 형식을 **Installer (*.exe)**로 고르면 설치 프로그램 하나(`EngineStudioSetup.exe`)를 만듭니다.

- 관리자 권한 없이 사용자별로 설치합니다(기본 `%LOCALAPPDATA%\Programs\Engine Studio`, 설치할 때 "아니요"를 누르면 다른 폴더 선택).
- 시작 메뉴 바로 가기, `.e999project` 더블클릭으로 에디터 열기, Windows **설치된 앱** 목록의 제거 항목을 등록합니다.
- 다시 설치하면 이전 설치 파일만 교체하고, 제거는 설치 목록(`EngineStudio.install`)에 있는 파일만 지웁니다. 같은 폴더에 둔 프로젝트·사용자 파일은 남습니다.
- 명령줄: `EngineStudioSetup.exe --silent --dir <폴더>`(무인 설치), `Uninstall.exe --uninstall --silent`(무인 제거), `--no-register`(바로 가기·레지스트리 생략). 실패 이유는 `%TEMP%\EngineStudioSetup.log`에 남습니다.
- Steam 배포는 Steamworks 앱 ID와 SDK가 필요해 아직 연결하지 않았습니다.

**현재 게임 프로젝트는 에디터 ZIP에 포함하지 않습니다.** 프로젝트 폴더를 별도로 전달하고 그 안의 `.e999project`를 열도록 안내하세요.

내보내기는 진행률과 취소를 제공합니다. 실패/취소하면 기존 완성 출력과 원본 프로젝트를 보존합니다. Debug 배포는 사용하지 않고 Release 런타임을 선택하세요.

Windows x64 대상이며 Windows 10/11 시스템 파일과 GPU 드라이버는 묶지 않습니다. RT는 DXR 지원 GPU, DLSS 기능은 SDK가 지원하는 NVIDIA GPU/드라이버가 필요합니다. 물리는 NVIDIA GPU 경로가 불가능하면 CPU로 대체합니다. 이 대체가 미지원 DLSS/RT 기능까지 사용할 수 있게 만드는 것은 아닙니다.

## 23. 따라 만드는 세 가지 세팅

### A. Blender 모델 확인용

1. New project → Editable scene.
2. BasicFloor 배치 → 모델 Import → Place → Focus.
3. 기본 조명을 유지하고 필요하면 Spot light를 추가합니다.
4. Free view에서 구도 → Capture view → Start camera.
5. Viewport preview는 Basic raster로 두고 재질/모델을 먼저 확인합니다.
6. 스켈레탈이면 Character / motion laboratory에서 클립과 표정을 시험합니다.
7. Save all.

### B. RT 조명·재질 비교용

1. 별도 폴더에 New standalone RT / DLSS 4.5 test project를 만듭니다.
2. RT 패널에서 Viewport preview → Ray tracing.
3. Quality, Transformer, RR 또는 NRD 하나를 선택합니다.
4. DOF/Motion blur/FG를 끄고 빛·반사부터 확인합니다.
5. DI → ReGIR → PT → 유리 → 안개 순서로 하나씩 비교합니다.
6. 저장할 값은 Save selected options to Engine.rb로 기록합니다.
7. Run으로 게임 카메라와 실제 출력/프레임 생성도 확인합니다.

### C. 게임 동작 연습용

1. New advanced gameplay test project를 만듭니다.
2. Run으로 원래 동작을 확인한 뒤 Stop합니다.
3. 플레이어 선택 → Inspector의 Script 이름 확인 → 해당 파일 열기.
4. 속도 같은 값 하나만 수정 → Save and validate → Run.
5. Runtime inspection과 debug.watch로 값을 확인합니다.
6. 원하는 모델로 바꾸기 전에 복사 저장해 원래 예제를 보관합니다.

## 24. 문제 해결

| 상황 | 확인할 순서 |
|---|---|
| 버튼이 비활성화됨 | Run/내보내기 중인지, 갤러리인지, 필요한 물체/에셋을 선택했는지 확인 |
| 물체 배치가 안 됨 | Editable scene으로 전환, 에셋 단독 미리보기에서 Return to scene, Run이면 Stop |
| 물체가 안 보임 | 목록 선택 → Focus, 크기/위치·카메라·조명 확인 |
| 카메라가 안 움직임 | Viewport 클릭, Free view인지 확인, 코드/숫자 입력 포커스 해제 |
| 기즈모 축이 겹쳐 보임 | 시점 이동, Object/World XYZ 확인, 숫자 입력 사용 |
| 기즈모가 안 보임 | 선택 여부, Run/에셋 단독 미리보기 여부, 중심이 시야 안인지 확인 |
| 재질 값이 안 바뀜 | Override material과 텍스처 사용 여부 확인 |
| 카메라 구도가 게임에서 다름 | Capture view와 Start camera 저장, 게임 카메라 스크립트 확인 |
| 조명 추가 후 화면이 바뀜 | 첫 사용자 조명에서 Default lights가 꺼지는 동작 확인 |
| 수정한 모델이 그대로임 | Blender GLB 다시 export → Source/Reimport. 파일 목록 Refresh와 모델 재변환 구분 |
| 코드 파일이 자동 실행 안 됨 | Engine.rb인지, Inspector Script로 연결했는지 확인 |
| 저장이 거부됨 | 외부 변경 충돌 확인, 수정본 별도 저장 → 최신 파일 Reload 후 합치기 |
| Run 시작 안 됨 | Issues에서 Ruby 문법·파일 누락·애니메이션 Apply 대기 확인 |
| 물체가 바닥을 통과함 | 바닥과 물체의 body/collider, 원점·크기·부모 관계 확인 |
| RT 미리보기인데 Run은 래스터 | 미리보기 override는 Run 설정과 별개. Engine.rb renderer 저장 후 Stop/Run |
| RT 화면이 너무 흐림 | DOF·Motion blur·안개를 순서대로 꺼서 원인 확인 |
| Advanced volume 차이 없음 | Fog 활성화·밀도와 산란 옵션 확인 |
| Advanced glass로 유리가 안 됨 | 모델에 유리 재질이 준비됐는지 확인 |
| FG 선택해도 활성화 안 됨 | Run·GPU 지원·표시 영역·창 활성화와 SDK 상태 확인 |
| PT 켜면 VRAM/시간 증가 | DLSS 입력 해상도와 path depth 낮춰 비교, PT OFF 비교 |
| 실행 중 바꾼 위치가 Stop 후 돌아옴 | 실행 복사본을 쓰는 정상 동작. 편집 상태에서 배치하고 저장 |
| 예제 Run에 이전 위치/진행이 남음 | default 게임 세이브를 읽은 것인지 확인. 프로젝트 저장과 state.save 구분 |
| 패널이 사라짐 | View에서 다시 표시 또는 Reset layout |
| 미리보기 오류 후 화면이 멈춤 | 저장 유지 → Issues/Console 확인 → Retry preview |
| 친구 PC에서 게임 안 켜짐 | 전체 ZIP/EXE 전달, 드라이버·DXR·GPU 물리 요구, 오류 로그 확인 |

버그를 전달할 때는 재현 순서, Preview/Run 여부, 렌더러·해상도, 바꾼 옵션과 **Export diagnostic report**를 함께 보내세요.

## 25. 메뉴와 단축키 찾아보기

### File

| 항목 | 용도 |
|---|---|
| New project / Open project / Recent projects | 프로젝트 만들기·열기 |
| Save all / Save project as… | 전체 저장·프로젝트 복사 |
| New script / Save | 새 Ruby 스크립트(VS Code로 열림) / 장면 저장 |
| Install VS Code extension | Engine999 VS Code extension 다시 설치 |
| Recover unsaved scene… | 장면 복구 초안 |
| Open in VS Code | 프로젝트를 VS Code로 열기 |
| 다섯 가지 New … test project | 이동·게임 시스템·캐릭터·게임플레이·RT 예제 |

### Project / Scene / Run / View

| 메뉴 | 항목 |
|---|---|
| Project | Open project folder, Reload project from disk, New scene, Save and validate project, Export diagnostic report, Export game as one EXE, Export editor development kit |
| Scene | Create editable scene, Undo, Redo, Duplicate selected object, Delete selected object, Focus selected object, Return from asset preview to scene, Drop to ground |
| Run | Run, Stop, Pause / resume, Advance one frame, Retry preview, Keep transforms from Run |
| View | 각 패널 표시, Tools 도구 모음, Reset layout, Reload theme, Copy selected issue, Clear issue list, Open session logs, Game UI preview, Command palette, Discord status |

### 단축키

| 키 | 동작 |
|---|---|
| **Ctrl+P** | **Command palette**: 메뉴 명령·장면 물체·스크립트·장면·모델/프리팹을 이름 일부로 찾아 바로 실행 (아래 설명) |
| Ctrl+U | Game UI preview 켜기·끄기 (13장) |
| Ctrl+K (Run 중) | Keep transforms from Run: 지금 위치를 기억했다가 Stop 후 고른 물체에 적용 (13장) |
| Ctrl+F | Hierarchy 검색 칸 |
| Ctrl+S | 현재 코드 저장, Viewport에서는 프로젝트 저장 |
| Ctrl+Shift+S | 전체 저장 |
| Ctrl+Alt+S | 코드 다른 이름 저장 |
| Ctrl+Z / Ctrl+Shift+Z | Undo / Redo. 입력 칸에 커서가 있으면 그 칸, 아니면 장면 |
| F9 (VS Code) | 현재 줄 중단점 켜기·끄기 (12장) |
| F5 / Shift+F5 | Run / Stop (중단점에서 멈춘 동안 F5는 스크립트 계속) |
| Ctrl+C / Ctrl+V | 선택 물체(자식 포함) 복사 / **복사한 위치에** 붙여넣기. 여러 번 붙여넣을 수 있고 붙여넣은 물체가 선택됨 |
| Ctrl+D | 선택 물체를 같은 위치에 바로 복제(복사+붙여넣기 한 번) |
| Delete | 선택 물체 삭제 |
| F | 선택 물체로 카메라 이동(Focus) |
| Alt+1 / 2 / 3 / 4 / 5 | Point light / Spot light / Camera / Decal / Audio 추가 |
| Ctrl+G / Ctrl+Shift+G | 선택 물체 묶기 / 묶음 풀기 |
| End | 선택 물체를 아래 표면에 내려놓기(Drop to ground) |
| Viewport 클릭 / Ctrl+클릭 | 물체 선택 / 선택에 더하기·빼기 |
| Ctrl+Shift+C | 지금 보는 화면을 카메라에 저장(Capture view) |
| Home | 카메라 미리보기에서 자유 카메라로 돌아가기(Free view) |
| Ctrl/Shift+목록 클릭 | 여러 물체 선택 |
| Ctrl+기즈모 드래그 | 스냅 사용 |
| ESC | 기즈모 드래그 취소 또는 게임 실행 종료 |
| W / E / R / Y | 기즈모 Move / Rotate / Scale / Move + Rotate |
| 오른쪽 버튼 누른 채 마우스 | 자유 카메라 회전 |
| V 또는 오른쪽 버튼 누른 채 WASD / QE / Shift | 자유 카메라 이동 · 가속 (누르고 있을 때만 이동. 놓으면 W / E / R은 기즈모 키) |
| 마우스 휠 (뷰포트 위) | 카메라 앞뒤 이동, 한 칸에 1 m |

### Command palette (Ctrl+P)

이름 일부만 쳐서 무엇이든 찾아 실행하는 창입니다. 글자를 띄엄띄엄 써도 됩니다(gup → Game UI preview). 띄어 쓴 단어는 모두 맞아야 합니다.

| 결과 종류 | Enter를 누르면 |
|---|---|
| Command | 그 메뉴 항목 실행 (오른쪽에 메뉴 위치·단축키·켜짐/꺼짐 표시) |
| Object | Hierarchy에서 선택하고 카메라를 맞춤 (검색 칸은 지워짐) |
| Script | VS Code로 열기 |
| Scene | 그 장면 열기 |
| Asset | 모델·프리팹을 보고 있는 화면 앞에 배치 |

- 맨 앞에 `>`를 쓰면 명령만, `@`를 쓰면 장면 물체만 찾습니다.
- 빈 칸일 때는 최근에 고른 항목(최대 12개)이 먼저 나오고, 그다음에 명령이 나옵니다.
- ↑↓로 고르고 Enter로 실행, Esc로 닫습니다.

단축키는 Viewport를 클릭해 둔 상태에서도 동작합니다. 숫자나 글자 칸에 입력 중일 때는 그 칸이 Delete·F 같은 키를 먼저 씁니다. 실행 중에는 Shift+F5(Stop), Ctrl+K(Keep transforms)와 디버거 키만 에디터가 가져가고 나머지 키는 게임에 갑니다. 버튼에 마우스를 올리면 단축키가 표시됩니다.

조명·카메라·데칼·오디오는 **지금 보는 화면 3 m 앞**에 생깁니다. Camera는 지금 보는 위치와 방향 그대로 놓입니다. 모델과 프리팹 배치는 이전과 같습니다. 게임플레이 키는 프로젝트 Ruby 설정을 따릅니다.

## 26. 지원 범위와 참고 문서

현재 에디터 장면은 노드 65536개, 렌더 객체(모델 파트) 65536개, 로컬 조명 16384개(래스터는 영향이 큰 8개만 그림, RT는 32개까지 전부 정확 계산하고 그보다 많으면 조명 그리드로 지점마다 닿는 조명만 계산)까지입니다. 독립 RT는 메시 16384개, 고유 머티리얼 텍스처 16384장까지입니다. 렌더러 용량 확대가 에디터 노드 제한 해제나 큰 맵 스트리밍 완성을 뜻하지는 않습니다.

스켈레탈은 자산당 128개 rig 노드, 정점당 4개 bone influence, 128 clips, 클립당 384 tracks, track당 10000 keys, primitive당 최대 12 morph를 지원합니다. 원본의 뼈·UV·재질·표정·클립이 준비되어야 자연스러운 결과를 낼 수 있습니다.

현재 없는 기능에는 대형 맵 스트리밍, Mega Geometry 계층 LOD/스트리밍 전체 통합, FBX/BLEND 직접 가져오기, 완전한 strand/cloth 솔버, 고급 시각 게임 UI 편집기, NavMesh 경로 탐색, 모든 외부 플러그인 자동 패키징, 자동 업데이트가 있습니다. 이 문서는 현재 동작을 설명하며 미구현 기능을 사용할 수 있다고 표시하지 않습니다.

| 더 자세히 볼 문서 | 내용 |
|---|---|
| [EditorSaving](EditorSaving.md) | 저장 충돌·백업·복구 |
| [SceneEditing](SceneEditing.md) | 모델/텍스처·장면·에셋 관리 |
| [SceneLightingCamera](SceneLightingCamera.md) | 조명·시작 카메라 |
| [EditorV1](EditorV1.md) | 프리팹·여러 장면·실행 생성·디버깅 |
| [EditorWorkflow](EditorWorkflow.md) | 검사·오류·진단 보고서 |
| [GameSystems](GameSystems.md) | 저장·WAV·게임 UI·노드 애니메이션·충돌 API |
| [Gameplay](Gameplay.md) | 이동·전투·대화·퀘스트·고급 캐릭터 |
| [SkeletalAnimation](SkeletalAnimation.md) | GLB 리그·클립·표정·IK·래그돌·재질 API |
| [ProductionTools](ProductionTools.md) | 애니메이션 제작·Reimport·성능 도구 |
| [DLSS](DLSS.md) / [RTFeatures](RTFeatures.md) | DLSS와 최신 RT 옵션 |
| [RTXImplementation](RTXImplementation.md) | RT 구현 범위와 검증 기록 |
| [Exporting](Exporting.md) | EXE/ZIP 배포·추출·의존성 |
| [QtEditor](QtEditor.md) | 테마·도킹·Qt UI 수정 |

참고 문서의 초기 설명과 후속 추가 기록이 충돌하면 최신 날짜의 구현 기록과 이 사용 설명서를 우선합니다. 특히 미리보기 FPS, Object/World 축, 게임 세이브, 캐릭터 RT 지원은 초기 설명 이후 변경되었습니다.


## 27. SHaRC 간접광 캐시

독립 RT의 SHaRC를 **View → DLSS 4.5 / standalone RT**에서 켤 수 있습니다. **SHaRC scene scale**로 셀 크기를 조절하고 실제 dispatch/reset 상태를 확인합니다. GUI 선택은 GI/PT와 충돌하지 않도록 서로 해제하며 **Save selected options to Engine.rb**로 저장할 수 있습니다. 프로젝트의 `Scripts/Engine.rb` → `configure_graphics`에서 `graphics.rt_sharc = true`, `graphics.rt_sharc_scale = 64`를 지정합니다. `rt_gi = true`, `rt_bounces`는 2 이상으로 설정하고 `rt_restir_gi` / `rt_restir_pt`는 false로 둡니다. 기본은 OFF입니다.

미리보기와 Run이 같은 설정을 읽습니다. 실행 중 스크립트에서도 변경할 수 있습니다. SHaRC와 ReSTIR GI/PT를 동시에 요청하면 오류를 표시합니다. DI/ReGIR과 NRD는 다른 단계이며 함께 사용할 수 있습니다. 작은 카메라 이동은 캐시를 유지하고, 물체·조명·장면 변경은 오래된 간접광을 초기화합니다.

이 기능은 넓고 거친 간접 반사에 쓰는 근사 캐시입니다. 원래 광선 추적과 픽셀별로 동일하지 않으며, 유리·금속·날카로운 반사와 primary detail을 캐시로 바꾸지 않습니다. 셀이 너무 촘촘하면 낮은 해상도에서 샘플이 쌓이지 않아 캐시 조회가 거의 성공하지 않을 수 있습니다. 이때 `rt_sharc_scale`을 줄여보세요. 자세한 설정·지원 범위·검증은 [SHARC 사용법](SHARC.md)을 참조하세요.

## 28. 움직이는 RT 간접광

같은 RT 설정창의 **GI / PT history**는 정지한 장면의 이전 간접광 샘플을 재사용합니다. **Moving ReSTIR GI**는 물체가 움직일 때 현재 프레임 이웃 샘플을 재사용합니다. 기본값은 둘 다 ON입니다. ReSTIR GI가 켜져 있어야 Moving 옵션이 작동하며 실제 실행 횟수를 상태 글에서 확인할 수 있습니다. **Save selected options to Engine.rb**로 저장합니다.

물체가 바뀐 프레임의 오래된 GI/PT 경로는 계속 버립니다. 움직이는 PT 전체 경로 재연결은 후속 작업입니다. Ruby 옵션과 정확한 범위는 [RT 움직임 설정](RTMotion.md)을 참조하세요.

## 29. 캐릭터 RT와 커브

Character lab의 기존 Skin/Eye/Hair 자산 설정을 RT에서도 읽습니다. RT 설정창의 **Character materials**로 적용 여부를 선택하고 저장할 수 있습니다. 머리카락은 UV의 V 방향을 따르는 RTXCR far-field 산란을 사용합니다. `.e999curves`는 Assets → Import / Source / Reimport로 triangle hair 자산으로 변환합니다. 배포본의 HairConverter로도 변환할 수 있습니다. 피부 확산과 눈·커브의 정확한 지원 범위는 [캐릭터 RT 사용법](RTCharacters.md)을 참조하세요.

## 30. RT 텍스처 필터

RT 설정창의 **RT texture filtering**에서 기존 하드웨어 필터와 RTXTF linear/cubic/Gaussian을 선택합니다. 기본은 기존 필터입니다. RTXTF는 시간 누적이나 DLSS RR로 노이즈를 수렴시키는 방식이라 단일 프레임이 더 거칠어질 수 있습니다. Alpha coverage에는 적용하지 않습니다. 설정·범위는 [RT 필터 사용법](RTTextureFiltering.md).


## 기본 Engine.rb: Raster / RT 옵션 묶음

새 프로젝트의 `Scripts/Engine.rb`에 현재 구현된 전체 그래픽 옵션과 사용 방법을 제공합니다. `graphics.use_rt = false`는 Raster, `true`는 독립 RT를 선택합니다. `graphics.raster.*`와 `graphics.rt.*`의 값은 서로 별도로 유지됩니다. 기능은 소문자 `true` / `false`로 켜고 끄며, 강도·거리·품질은 각 줄의 주석에 나온 숫자/심볼로 설정합니다.

- `graphics.raster.ssr = true`: Raster 화면 공간 반사 활성화.
- `graphics.rt.nrd = true`: RT NRD 활성화. Ray Reconstruction과 하나를 선택합니다.
- `graphics.rt.dlss = true`: DLSS 활성화. `dlss_quality`에 품질을 선택합니다.
- `graphics.rt.frame_generation = true`: Run에서 프레임 생성 활성화. `frame_multiplier`는 2/3/4, GPU 지원 필요.
- `graphics.rt.texture_filtering = true`: RTXTF 활성화. `texture_filter`는 1/2/3.

저장하면 미리보기가 직접 대입 설정을 읽습니다. 게임 로직은 Run에서만 실행합니다. Raster 편집 미리보기는 기본 조명이므로 최종 후처리는 Run에서 확인하세요. 렌더러/DLSS 시작 설정은 Stop 후 바꾸고 다시 Run하세요. RT 패널의 설정 저장은 그룹별 값과 주석을 유지합니다. 기존 프로젝트는 자동 덮어쓰지 않으므로 새 템플릿의 필요한 줄을 복사하세요. 상세 범위·제약은 기본 스크립트 주석과 `Docs/Studio.md`를 참고하세요.
