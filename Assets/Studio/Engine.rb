# Engine999 기본 씬/그래픽 설정. Ruby 불리언은 true / false (대문자 True/False 사용 금지).
# 저장하면 정지 상태의 미리보기가 설정을 읽습니다. 게임 코드는 Run에서만 실행됩니다.
# configure_graphics에는 아래처럼 직접 대입하세요. 조건문/변수/함수 호출은 미리보기에서 해석하지 않습니다.
# 편집 미리보기는 기본으로 최종 품질을 보여 줍니다. 프레임 생성은 Run에서만 사용합니다.
# 기존 프로젝트 스크립트는 자동 덮어쓰지 않습니다. 이 템플릿을 복사하거나 필요한 줄만 추가하세요.
def configure_graphics
  # ==================== 품질: Engine999 기본 그래픽 ====================
  # 품질은 엔진이 정합니다. 세부 옵션(SSR, AO, bounces, ReSTIR, DLSS 등 약 140개)은 직접 바꾸지 않는 것을 권장합니다.
  # 꼭 필요하면 Docs/GraphicsReference.md에서 바꿀 줄만 복사해 preset 줄 아래에 붙이세요(에디터 Graphics 패널의 Advanced와 같음).
  graphics.preset = :auto # 권장. GPU에 맞춰 고름: RTX 40/50 = :ultra(RT 경로 추적 GI·ReSTIR·DLSS Quality), RTX 20/30·Radeon·Arc = :high(Raster 전체 효과 + 미리 구운 조명), 전용 메모리 6 GiB 미만 = :medium, 내장 그래픽 = :low. 고정하려면 :ultra / :high / :medium / :low. :auto는 auto_quality도 켬. RT를 고른 GPU에 DXR 1.1이 없으면 Raster로 실행.
  graphics.auto_quality = true # GPU 사양(hardware tier high/mid/low/integrated)에 맞는 단계에서 시작. 에디터 미리보기는 해상도만 100~50% 조절. Run에서는 GPU가 target_fps를 못 맞추면 품질을 한 단계씩 낮추고, 여유가 6초 이어지면 다시 올림(이 스크립트 값보다 높아지지 않음). RT: DLSS 단계(DLSS 없으면 렌더 해상도 85/70/50%) → bounces 2·ReSTIR PT 끔 → bounces 1·ReSTIR GI 끔. Raster: SSR/AO 샘플 축소 → 해상도 85% → SSR·산란 끔 → 70% → 60%·AO 끔. RT 시작 단계: high 0, mid(RTX 20/30·타사) 1, low(6 GiB 미만) 3, integrated 5. Raster: 0/0/1/2. CPU가 느린 경우(GPU 여유)는 낮추지 않음. false = 항상 아래 값 그대로.
  graphics.target_fps = 60 # 20..240. auto_quality가 맞추려는 프레임 수. vsync를 켰다면 모니터 주사율 이하로.
  graphics.resolution = :window # 내부 렌더 해상도. :window = 게임 창/에디터 뷰포트 크기를 따름. 고정하려면 [1920, 1080], [3840, 2160] = 4K (각 64..8192).
  graphics.preserve_aspect = true # 창에 맞출 때 화면 비율 유지.
  graphics.vsync = false # true면 수직 동기화.
  graphics.gpu_profiling = false # true면 GPU 패스 시간 수집 (분석용).

  # ==================== 장면 분위기 ====================
  # 게임마다 정하는 화면 느낌입니다. 자유롭게 바꾸세요. 하늘 줄은 Raster와 RT에 함께 적용됩니다.
  graphics.sky = true # 물리 하늘(레일리/미 산란)을 배경·환경광으로 쓰고 태양 방향·색(노을 붉은색, 밤 0)을 맞춤. false면 HDRI 환경(Docs/GraphicsReference.md의 hdri_map).
  graphics.time_of_day = 10.0 # 0..24시.
  graphics.sun_azimuth = 0.0 # 0..360도. 태양 경로 회전.
  graphics.latitude = 40.0 # -89..89도.
  graphics.sky_haze = 1.0 # 0..10. 대기 미립자(클수록 뿌옇고 노을이 짙음).
  graphics.clouds = 0.0 # 0..1. 구름 덮임 정도(0 = 맑음). 하늘·환경광에 그려지며 그림자는 없음.
  graphics.raster.exposure = -0.3 # Raster 노출 -10..10 EV. (미리 구운 조명이 있으면 baked_exposure 1.0를 씀)
  graphics.rt.exposure = 0.0 # RT 노출 보정 -10..10 EV. RT는 자동 노출이 켜져 있어 이 값만큼 밝기를 더하거나 뺌.
end

# 게임 로직은 아래 start/update에 추가하세요. 정지 상태에서는 실행하지 않습니다.
# def start
#   # 카메라/물리/애니메이션/소리/UI/저장 API는 에디터 사용 설명서의 예제를 참고하세요.
# end
# def update(dt)
#   # 실행 중에도 graphics.time_of_day = 18.0 등의 설정 변경 가능.
#   # preset·렌더러 / DLSS 시작 옵션은 Stop 후 변경하고 Run을 다시 시작하세요.
# end
# 신규 그래픽 기능을 추가할 때 Worker.rb STANDARD_RASTER / STANDARD_RT와 Docs/GraphicsReference.md를 함께 갱신합니다.
