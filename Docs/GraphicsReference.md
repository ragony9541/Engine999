# 그래픽 고급 설정 레퍼런스 (권장하지 않음)

Engine999는 기본 그래픽을 엔진이 정합니다. 새 프로젝트의 `Scripts/Engine.rb`에는 품질 preset 한 줄과 장면 분위기(하늘·시간·노출) 몇 줄만 들어 있습니다.

```ruby
graphics.preset = :auto   # 권장. GPU에 맞춰 :ultra / :high / :medium / :low 중 하나를 고르고 auto_quality를 켭니다.
```

| preset | 렌더러 | 내용 | :auto가 고르는 PC |
|---|---|---|---|
| `:ultra` | RT | 경로 추적 GI, ReSTIR DI/GI, DLSS Quality + Ray Reconstruction | RTX 40 / 50 (전용 메모리 10 GiB 이상) |
| `:high` | Raster | 모든 Raster 효과 + 미리 구운 조명, DXR 1.1 GPU는 Hybrid(ray traced 그림자·AO·반사) | RTX 20 / 30, Radeon, Arc 등 6 GiB 이상 |
| `:medium` | Raster | SSR·AO 샘플 축소, 절반 해상도 안개 | 전용 메모리 6 GiB 미만 |
| `:low` | Raster | SSR·GTAO·bloom·투과·로컬 그림자 끔 | 내장 그래픽 (2 GiB 미만), D3D12 feature level 12_0이 없는 GPU (legacy) |

**RT(`:ultra`, 경로 추적)는 NVIDIA RTX GPU 전용입니다.** DLSS Ray Reconstruction이 있으면 RR로 노이즈를 지웁니다. RR이 없으면(DLSS 또는 RR 끔, RR이 실행 중 실패) 간접광은 NRD(`graphics.rt.nrd`가 꺼져 있어도 자동으로 켬), 직접광은 엔진의 DI denoiser가 걸러서 그림자가 흐려지지 않습니다. NVIDIA가 아닌 DXR 1.1 GPU와 GeForce GTX도 **Hybrid Raster**(`graphics.raster.hybrid`: Raster + ray traced 그림자·AO·반사)로 실행합니다. 개발용 `E999_PT_WITHOUT_RR=1`은 GPU와 상관없이 경로 추적으로 실행하고, `E999_DI_DENOISE=0`은 직접광도 NRD로 보냅니다(예전 방식, 비교용).

등급: RT(NVIDIA RTX, RR 또는 NRD + DI denoiser) → Hybrid Raster(다른 DXR 1.1 GPU) → Raster(GTX 등 D3D12) → D3D11 Raster(feature level 12_0이 없는 GPU).

모든 preset은 먼저 아래 목록의 값(**Engine999 표준 그래픽**, Worker.rb `STANDARD_RASTER` / `STANDARD_RT`)을 적용하고, 그 위에 자기 품질 값을 씁니다. 그래서 스크립트에 아래 줄이 하나도 없어도 화면은 이 표준 값으로 나옵니다. RT를 고른 PC가 DXR 1.1을 지원하지 않으면 Raster로 실행합니다.

D3D12 feature level 12_0이 없는 GPU(Kepler GTX 600 / 700, Haswell·Broadwell 내장 그래픽, Radeon HD 7000 GCN 1.0 등)에서는 엔진과 에디터가 자동으로 **D3D11 renderer**로 실행합니다. 같은 Raster 화면(같은 shader, 같은 효과)이고, RT·DLSS·NVIDIA Flow·GPU cloth·light baking은 꺼집니다(이미 구워 둔 조명은 씁니다). hardware tier는 legacy가 되어 `:auto`는 `:low`, `auto_quality`는 Raster 3단계에서 시작합니다.

`:ultra` 측정 (2026-11-30, RTX 5090, NVIDIA Zero Day 맵 528만 삼각형·발광체 다수, 4K, DLSS Quality + RR, Frame Generation 끔): 정지 24.9ms(약 40 fps), 이동 18.0ms(약 56 fps). 정지 화면 깜빡임 평균 0.24/255. 같은 장면에서 다른 조합은 이득이 없었습니다: DLAA 52ms, ReSTIR PT 62ms에 이동 오차 2배, bounces 4는 +4ms에 이동 오차 증가, bounces 2는 13ms지만 깜빡임 증가, ReGIR·OMM은 차이 없음, SER는 89ms. 다른 장면·GPU의 성능을 보장하는 수치는 아닙니다.

## 세부 옵션을 바꾸려면

권장하지 않습니다. 기본 그래픽은 여러 GPU에 맞춰 둔 값이고, 세부 값을 바꾸면 `auto_quality`는 그 값보다 품질을 올리지 않습니다. 그래도 필요하면 아래에서 바꿀 줄만 복사해 `configure_graphics`의 `graphics.preset` 줄 **아래**에 붙이세요. preset 줄보다 위에 있으면 preset이 덮어씁니다.

- 에디터 Graphics 패널의 **Advanced (not recommended)** 를 펼쳐 바꿔도 같은 줄이 Engine.rb에 써집니다.
- 테스트용: 환경 변수 `E999_FORCE_HARDWARE_TIER=0..4`(0 high, 1 mid, 2 low, 3 integrated, 4 legacy)을 두고 에디터나 게임을 켜면, 다른 사양의 PC에서 `:auto`와 `auto_quality`가 무엇을 고르는지 볼 수 있습니다.
- 테스트용: `E999_GRAPHICS_API=d3d11`은 D3D12 GPU에서도 D3D11 renderer로 실행합니다(hardware tier는 GPU 그대로). `E999_GRAPHICS_API=d3d12`는 D3D11로 넘어가지 않고 D3D12 오류를 그대로 보여 줍니다.
- 기존 프로젝트의 스크립트는 자동으로 바뀌지 않습니다. 옛 템플릿처럼 모든 줄이 적힌 스크립트는 그대로 동작합니다.

## 전체 옵션 (표준 값)

아래는 옛 기본 템플릿의 `configure_graphics` 전체입니다. 각 줄의 값이 표준 값이고, 주석에 켜는 법·조건·숫자 범위가 있습니다.

```ruby
def configure_graphics
  # 아래 줄마다 기능 하나를 직접 정합니다(기본값은 Ultra 품질). 품질 프리셋 :ultra(RT 경로 추적·실시간 조명, 연기 물리 축소) / :high(Raster 모든 효과 + 미리 구운 조명)
  # / :medium / :low 는 graphics.preset 줄로 고를 수 있고, 프리셋 뒤에 적힌 줄이 우선합니다. 주석(#)으로 시작하는 줄은 적용되지 않습니다.
  # graphics.preset = :ultra # 선택 사항. 주석을 풀면 아래 옵션을 품질 묶음 값으로 한꺼번에 정하고, 이 줄 아래에 적힌 줄이 다시 그 값을 바꿉니다.
  # 공통: false = Raster, true = 독립 RT. 렌더러 변경 후 Run은 Stop → Run으로 다시 시작하세요.
  graphics.use_rt = true # 기본은 RT. DXR 1.1 GPU가 없으면 false(Raster)로 바꾸세요.
  graphics.resolution = :window # 내부 렌더 해상도. :window = 게임 창/에디터 뷰포트 크기를 따름. 고정하려면 [1920, 1080], [3840, 2160] = 4K (각 64..8192).
  graphics.preserve_aspect = true # 창에 맞출 때 화면 비율 유지.
  graphics.vsync = false # true면 수직 동기화.
  graphics.gpu_profiling = false # true면 GPU 패스 시간 수집 (분석용).
  graphics.auto_quality = true # GPU 사양(hardware tier high/mid/low/integrated)에 맞는 단계에서 시작. 에디터 미리보기는 해상도만 100~50% 조절. Run에서는 GPU가 target_fps를 못 맞추면 품질을 한 단계씩 낮추고, 여유가 6초 이어지면 다시 올림(이 스크립트 값보다 높아지지 않음). RT: DLSS 단계(DLSS 없으면 렌더 해상도 85/70/50%) → bounces 2·ReSTIR PT 끔 → bounces 1·ReSTIR GI 끔. Raster: SSR/AO 샘플 축소 → 해상도 85% → SSR·산란 끔 → 70% → 60%·AO 끔. RT 시작 단계: high 0, mid(RTX 20/30·타사) 1, low(6 GiB 미만) 3, integrated 5. Raster: 0/0/1/2, legacy(D3D12 FL 12_0 없음, D3D11 renderer) 3. CPU가 느린 경우(GPU 여유)는 낮추지 않음. false = 항상 아래 값 그대로.
  graphics.target_fps = 60 # 20..240. auto_quality가 맞추려는 프레임 수. vsync를 켰다면 모니터 주사율 이하로.

  # ==================== Raster ====================
  # 효과를 켜려면 해당 줄을 true로 변경. 강도/품질/거리 값은 숫자를 유지하세요.
  graphics.raster.ssao = false # SSAO. GTAO와 함께 켜기보다는 하나를 선택하세요.
  graphics.raster.gtao = true # GTAO 주변광 차폐 (반경 1.5 m). 켜면 ssao = false여도 AO가 적용됩니다. Raster(D3D12, D3D11)에서는 taa가 켜져 있을 때 screen-space GI도 함께 돕니다(절반 해상도, depth buffer를 따라간 ray가 지난 프레임 화면 색을 모음): 구운 조명 위에서는 가림과 색 번짐만, 구운 조명이 없으면 반사광으로 최대 4배까지 밝힘. Hybrid GI가 켜져 있으면 그쪽을 씁니다. 태양 그림자는 모든 Raster tier에서 PCSS(물체에서 멀수록 부드러운 반그림자)입니다.
  graphics.raster.hybrid = true # Hybrid tier: Raster 위에 ray traced 그림자(태양·그림자 켠 로컬 조명, 부드러운 태양 반그림자), AO(반경 1 m, 켜진 AO를 대신함), 반사(화면 밖이나 가려진 반사 지점도 그 물체의 재질·태양·하늘/구운 빛으로 칠함), GI(절반 해상도 ray 1개 + 시간 누적 + 필터, 하늘/구운 간접광을 대신함; 구운 조명이 없어도 실시간 간접광). 조건: DXR 1.1 GPU(RTX 20 이상, Radeon RX 6000 이상, Arc). GTX와 D3D11 renderer, hardware tier low 이하에서는 자동으로 꺼집니다. alpha cut-out 물체의 그림자는 shadow map이 그대로 맡습니다. false = 순수 Raster.
  graphics.raster.ao_samples = 32 # SSAO 샘플: 16 / 32 / 64.
  graphics.raster.ssr = true # 화면 공간 반사 (화면 밖 물체는 반사 불가). Raster(D3D12, D3D11)에서는 옵션 없이 카메라 주변 reflection probe grid(75개, 자동 캡처와 blending)가 화면 밖 반사를 채웁니다. 방 단위 reflection probe를 쓰는 장면에서는 그쪽을 씁니다.
  graphics.raster.ssr_steps = 72 # SSR 탐색: 48 / 72.
  graphics.raster.color_grading = true # Raster 색 보정 켜기 (아래 saturation / contrast / temperature / tint 적용).
  graphics.raster.saturation = 1.0 # 채도 0..2 (0 = 흑백).
  graphics.raster.contrast = 1.0 # 대비 0.5..2.
  graphics.raster.temperature = 0.0 # 색온도 -1 (차갑게) .. 1 (따뜻하게).
  graphics.raster.tint = 0.0 # 틴트 -1 (마젠타) .. 1 (그린).
  graphics.raster.vignette = 0.0 # 비네트 0..1 (0 = 꺼짐).
  graphics.raster.film_grain = 0.0 # 필름 그레인 0..1 (0 = 꺼짐).
  graphics.raster.chromatic_aberration = 0.0 # 색수차 0..1 (0 = 꺼짐).
  graphics.raster.sharpen = 0.0 # 샤픈 0..1 (0 = 꺼짐).
  graphics.raster.taa = true # 시간축 안티앨리어싱.
  graphics.raster.bloom = true # 밝은 부분의 번짐.
  graphics.raster.bloom_strength = 0.09 # 0..2.
  graphics.raster.auto_exposure = false # 자동 노출. false면 아래 수동 노출 사용.
  graphics.raster.exposure = -0.3 # -10..10 EV.
  graphics.raster.filmic = true # Filmic 톤 매핑.
  graphics.raster.hdri = true # 환경맵 조명.
  graphics.raster.environment = 3.0 # 환경광 강도 0..10. Raster는 간접광(GI)이 없어서 물리 하늘만으로는 그늘·실내가 거의 검게 나옵니다. 3 부근이 RT 화면과 비슷하고, 미리 구운 조명(Bake lighting)을 쓰면 더 자연스럽습니다.
  graphics.raster.sun = 1.5 # 태양광 강도 0..20. 물리 하늘(sky = true)일 때 해 방향으로 그림자를 만드는 직사광. 1.5 = RT 기본 화면과 비슷한 밝기.
  graphics.raster.hdri_map = "" # 환경 파노라마. "" = 기본 Studio.hdr, 또는 프로젝트의 "Assets/....hdr" / ".exr"(2:1). hdri = true 필요.
  graphics.raster.hdri_intensity = 1.0 # 0..10. HDRI 밝기.
  graphics.raster.hdri_rotation = 0.0 # 0..360도. HDRI를 세로(Y)축 둘레로 회전.
  graphics.raster.baked_lighting = true # 미리 구운 간접광(하이·미디움·로우 프리셋 기본). 에디터 Graphics 패널의 Bake lighting이 Lighting/<장면>.e999light를 만듭니다(DXR 1.1 GPU에서 굽고, 결과는 모든 GPU에서 사용). 프로젝트가 래스터로 실행되는데 파일이 없거나, 구운 뒤 장면이 옮겨지거나 커져 격자가 장면을 다 덮지 못하면(격자 + 1.25칸 밖으로 나감) 에디터 미리보기가 장면을 열 때 한 번 자동으로 굽습니다. 격자 밖의 표면은 가장 가까운 프로브 빛을 씁니다. 파일이 없으면 환경광을 씁니다(실내도 하늘빛을 그대로 받아 밝게 뜸). 프로브 격자 안의 정적 간접광이며 움직이는 물체·시간 변화는 다시 구워야 합니다. 방 높이처럼 얇은 축은 Probe spacing보다 촘촘하게(최소 4칸) 굽고, 하늘이 가려진 곳의 환경 반사는 구운 빛의 색과 밝기로 다시 칠합니다(실내 유광 바닥이 파란 하늘을 비추지 않음).
  graphics.raster.baked_exposure = 0.0 # -10..10 EV. 구운 조명이 실제로 적용될 때 exposure 대신 쓰는 수동 노출(auto_exposure = false일 때). 0 EV에서 Zero Day의 기둥·바닥이 RT(자동 노출)와 같은 밝기입니다(2026-12-05 측정; 이전 기본 1.0은 약 1 EV, 1.5는 더 과노출).
  graphics.raster.sky = true # true: RT와 같은 물리 하늘(레일리/미 산란)을 환경광·배경으로 쓰고 태양 방향·색(노을 붉은색, 밤 0)을 맞춤. hdri_map보다 우선. 직사광은 sun > 0 필요. false면 hdri_map 환경.
  # 하늘을 바꾸면 CPU에서 약 0.1초 걸려 다시 만듭니다(스크립트로 계속 바꾸면 0.5초마다 반영).
  graphics.raster.time_of_day = 10.0 # 0..24시.
  graphics.raster.sun_azimuth = 0.0 # 0..360도. 태양 경로 회전.
  graphics.raster.latitude = 40.0 # -89..89도.
  graphics.raster.sky_haze = 1.0 # 0..10. 대기 미립자(클수록 뿌옇고 노을이 짙음).
  graphics.raster.clouds = 0.0 # 0..1. 구름 덮임 정도(0 = 맑음). 하늘·환경광에 그려지며 그림자는 없음. 0.5를 넘으면 흐린 날: 직사광이 줄고(1이면 15%) 구름 사이 하늘이 회색으로 어두워짐(RT도 같음).
  graphics.raster.day_of_year = 125.0 # 1..366. 날짜(계절). 태양 높이·낮 길이·달 모양이 따라감. graphics.season = :spring / :summer / :autumn / :winter 로도 지정(80 / 172 / 266 / 355, 북반구 기준, latitude < 0이면 계절이 반대).
  graphics.raster.moon = true # 밤에 달이 뜨고 달빛(태양의 약 2%, 위상에 따라 15..100%)이 그림자 광원이 됨. 달빛이 대기에 산란해 달밤 하늘이 파랗게 됨.
  graphics.raster.stars = 1.0 # 0..2. 별(화면 픽셀 단위로 셰이더에서 그림)과 은하수 밝기. 0 = 끔. 해가 지평선 아래 2..10도에서 서서히 나타나고 시간·날짜에 따라 회전.
  graphics.raster.day_length = 0.0 # 0..1440분. 게임 하루가 실제 몇 분인지. 0 = 시간 정지. >0이면 time_of_day부터 시간이 흐르고 24시간마다 day_of_year가 하루씩 넘어감. Raster는 밤에 노출을 최대 +1.8 EV 자동으로 올림.
  graphics.raster.rain = 0.0 # 0..1. 내리는 비(빗줄기, 웅덩이 물결). graphics.weather = :clear / :cloudy / :rain / :storm / :snow / :blizzard 로 rain·snow·clouds를 한꺼번에 지정. 지붕 아래(위에서 내려다본 rain cover map, 카메라 주변 96 m)는 젖지 않고 비도 안 보임.
  graphics.raster.snow = 0.0 # 0..1. 내리는 눈송이.
  graphics.raster.wetness = -1.0 # -1..1. -1 = 자동(비가 오면 약 25초에 젖고 약 3분에 마름). 0..1 = 젖은 정도를 직접 지정(어두워지고 반짝임).
  graphics.raster.snow_cover = -1.0 # -1..1. -1 = 자동(눈이 오면 약 1분에 쌓이고 약 4분에 녹음). 0..1 = 위를 향한 면에 쌓인 눈을 직접 지정.
  graphics.raster.puddles = 0.6 # 0..1. 평평한 바닥의 물웅덩이 양(젖었을 때). 0 = 웅덩이 없음.
  graphics.raster.lightning = 0.0 # 0..1. 폭풍 번개. 0 = 없음. 1이면 약 5초, 0.05면 약 28초마다 무작위로 침. 번쩍임 2~3번(약 0.4초), 4번 중 1번은 구름 속 번쩍임만. 하늘과 지붕 없는 면이 밝아짐(rain cover map). weather = :storm은 0.7.
  graphics.raster.dynamic_probe = false # 동적 반사 프로브 갱신 (GPU 비용 증가).
  graphics.raster.fog = true # 거리 안개.
  graphics.raster.fog_density = 0.0008 # 소광 밀도 0..1. 낮추면 옅어짐.
  graphics.raster.fog_start = 6.0 # 시작 거리 0..10000.
  graphics.raster.half_fog = false # 안개 패스를 절반 해상도로 계산.
  graphics.raster.sun_scattering = false # 태양광 산란.
  graphics.raster.local_scattering = false # 로컬 조명 산란.
  graphics.raster.decals = true # 데칼.
  graphics.raster.fluid = false # NVIDIA Flow 연기·불(스크립트 fluid.emitter). 방출기가 있을 때만 비용이 듭니다. 톤매핑 전 HDR에 합성, 장면 깊이로 가려짐.
  graphics.raster.fluid_cell_size = 0.01 # 0.002..0.1 m. 시뮬레이션 격자 크기. 작을수록 세밀하지만 느림. 바꾸면 기존 연기는 지워집니다.
  graphics.raster.fluid_emission = 1.0 # 0..10. 불꽃 밝기 배율(합성 색 배율). 연기 색에도 곱해집니다.
  graphics.raster.transparency = true # 투명 패스.
  graphics.raster.transmission = true # 투과 재질.
  graphics.raster.wind = true # 바람 변형.
  graphics.raster.lod = true # 거리별 LOD. 직접 만든 LOD가 없는 정적 메시(삼각형 256개 이상, 알파 테스트·투명 제외)는 불러올 때 자동 LOD(최대 3단계, 매번 절반)를 만들고, 화면 오차가 0.75 픽셀 이하일 때만 바꿉니다. 정점은 원본과 공유하고 index만 늘어납니다.
  graphics.raster.culling = true # 보이지 않는 물체 제거. 박스 occluder(CPU)와, depth prepass(SSAO 또는 SSR 켜짐)가 있으면 GPU에서 거릅니다: prepass는 두 단계(지난 프레임에 보인 물체 먼저, 나머지는 그 depth로 검사), opaque는 완성된 prepass depth로 검사합니다(화면 변화 없음). 태양 cascade와 비 덮개 map도 두 단계로 그립니다: 큰 caster(256 texel 이상) 먼저, 나머지는 그 depth로 GPU에서 검사합니다(그림자 변화 없음). Shadow map에서 1 texel보다 작은 caster는 그리지 않고, 자동 LOD는 shadow map texel 기준으로 고릅니다.
  # 아래 항목은 내장 갤러리 시연용. 사용자 씬의 개별 조명/재질은 Inspector에서 설정합니다.	
  graphics.raster.normal_maps = true # 갤러리 노멀맵.
  graphics.raster.normal_strength = 0.6 # 갤러리 노멀 강도 0..4.
  graphics.raster.local_shadows = true # 갤러리 로컬 그림자.
  graphics.raster.point_light = true # 갤러리 점광원.
  graphics.raster.flashlight = true # 갤러리 손전등.
  # 디버그는 기본 false. 결과 확인 후 다시 꺼두세요.
  graphics.raster.ao_debug = false # AO 시각화.
  graphics.raster.motion_debug = false # 모션 벡터 시각화.
  graphics.raster.cascade_debug = false # 그림자 캐스케이드 시각화.

  # ==================== RT ====================
  # 위 graphics.use_rt = true로 선택. RTX/DXR 지원 GPU와 드라이버가 필요합니다.
  # 로컬 조명(점/스포트): RT는 최대 16384개를 모두 사용합니다. 32개 이하는 모든 조명을 정확히 계산하고(범위 안 조명만 그림자 광선),
  # 32개를 넘으면 조명 그리드(카메라 중심 2/4/8/16m 셀, 반경 약 512m)가 자동으로 켜져 각 지점은 범위가 닿는 조명만 봅니다(별도 설정 없음).
  # 셀 목록이 8개 이하인 지점은 정확히, 그보다 많으면 그 목록 안에서만 RIS/ReSTIR DI로 골라 편향 없이 계산합니다.
  # 노이즈와 비용은 씬 전체 조명 수가 아니라 한 지점에 닿는 조명 수를 따릅니다. 조명 range를 필요한 만큼만 주세요.
  # (측정: 야외 10000개, 4K DLSS Quality+RR 추적 13.3ms로 큰 범위 조명 32개 장면 16.1ms보다 가볍고, 이동 오차는 32개 장면 수준.)
  # 셀 하나에 닿는 조명이 64개를 넘거나 그리드 밖(먼 거리)인 지점은 전체 조명에서 고릅니다(regir=true가 이 경우를 돕습니다).
  # restir_pt=true의 경로 NEE는 아직 그리드 없이 전체 조명에서 고릅니다(조명이 아주 많으면 PT 간접광 노이즈 증가).
  # Raster는 카메라 기준 영향이 큰 8개만 그립니다. 에디터 씬은 노드 65536개, 렌더 객체(모델 파트) 65536개,
  # RT 메시 16384개, 고유 머티리얼 텍스처 16384장까지. 같은 텍스처를 쓰는 객체는 텍스처 슬롯 하나를 공유합니다.
  graphics.rt.gi = true # 간접광.
  graphics.rt.bounces = 3 # 경로 깊이 1..8. GI/SHaRC/ReSTIR GI는 2 이상 권장.
  graphics.rt.accumulation = true # 시간 누적. 움직이거나 씬이 변경되면 이력을 검증/초기화.
  graphics.rt.denoise = true # 내장 깊이/노멀 기반 필터.
  graphics.rt.nrd = true # NRD RELAX 확산/정반사 노이즈 제거.
  graphics.rt.ray_reconstruction = true # DLSS RR: 아래 dlss=true, DLAA 또는 SR 선택 필요.
  # 둘 다 켜면 RR 경로가 우선하고, RR을 쓸 수 없는 GPU에서는 NRD가 대신 동작합니다(RR 동작 중 NRD 비용 없음).
  # NRD는 확산/정반사만 걸러냅니다(NRD 자체 반딧불 억제는 끔: 움직일 때 화면이 어두워져서. 엔진의 노출 기준 상한은 그대로). 유리·안개·볼륨 성분은 카메라/조명/물체가 멈춰 있는 동안 점진 누적됩니다.
  # RR을 끄고 DLSS SR을 사용할 때도 NRD는 정지 상태에서 계속 동작합니다.
  # 네이티브 해상도에서만 정지 후 점진 누적이 NRD를 대신합니다.
  # 반딧불 억제(항상 적용): 두 번째 반사 이후 간접광과 안개 산란 샘플은 노출 기준 밝기 상한으로 제한됩니다.
  graphics.rt.restir_di = true # RTXDI 직접광 재사용. 4K/DLSS Quality 기준 약 3ms. roughness 0.7 미만 표면은 반사 방향 광선 1개를 후보에 더해 매끈한 바닥에 발광 패널 반사가 남음.
  # DI 재사용은 이전 프레임 샘플의 가시성을 다시 검사합니다. 가려진 샘플도 이력에 보관하므로
  # 가시성 검사 생략 최적화는 사용하지 않습니다(시간 경과에 따른 직접광 증폭 방지).
  # RR과 DI/GI를 함께 쓰면 이전 프레임의 재사용 위치를 프레임마다 섞어,
  # 정지 화면에서 같은 노이즈 패턴이 시간 이력에 고정되는 것을 줄입니다. 별도 설정은 없습니다.
  graphics.rt.regir = false # 직접광용 카메라 중심 조명 그리드. restir_di=true와 함께 사용.
  # 카메라 중심 16^3 셀(4m), 셀당 조명 512개. 조명이 많은 씬에서 켜세요(4K 기준 약 0.2ms).
  # 그리드는 점/스포트 조명(32개 초과분)에만 쓰고 발광 메시는 균등하게 고릅니다. 발광 메시만 있는 씬에서는 효과가 없습니다.
  graphics.rt.restir_gi = true # 거친 표면 간접광 재사용. gi=true, bounces>=2. 약 1.3ms.
  graphics.rt.restir_pt = false # 경로 재사용/재연결. GI와 동시에 선택하면 PT가 우선. 태양·전등·발광 메시의 간접광을 모두 샘플링. bounces를 ReSTIR GI와 같은 깊이로 씀. 재사용 길이는 GI와 같음(이력 2프레임, 공간 샘플 1개).
  graphics.rt.gi_pt_temporal = true # 유효한 이력의 GI/PT 시간 재사용.
  # 움직이는 PT: PSS 재생/NEE 재연결과 삼각형 끝점·후속 경로의 현재/이전 기하 이전. 이 프레임에 움직이지 않은 기하를 지나는 경로는 저장된 빛을 그대로 재연결합니다.
  # 후속 BSDF/PDF/가시성 및 면적·PSS Jacobian을 재평가합니다. 유리/헤어 기하 후속 경로는 보수적으로 제외.
  # 역방향 MIS 평가 후 끝점·방사휘도·PDF·재연결 Jacobian을 현재 프레임 값으로 복원합니다.
  # 끝점 정보의 이력은 입력 해상도에 따라 1..8프레임. 메타데이터 목표 512MiB, 최소 두 프레임은 초과 가능.
  # 해당 이동 기하 경로의 최종 GPU validation은 진행 중입니다. Docs/ReSTIRPTMotion.md 참고.
  graphics.rt.gi_motion_spatial = true # 움직이는 씬에서 현재 프레임 GI 공간 재사용.
  # NVIDIA NRC 0.14: 실제 프레임별 Tensor Core 학습/조회/HDR 합성. 지원 GPU/드라이버 필요.
  # gi=true, bounces>=2. sharc/restir_gi/restir_pt=false 필요 (DI/ReGIR/NRD/DLSS는 병용).
  # 학습은 8회 경로 추적; 변화에 적응하는 근사이며 수렴 초기에 오차가 있습니다.
  # 유리·발광·character 전용 lobe와 bounds 밖 표면은 캐시에 종료하지 않고 계속 추적합니다.
  # SER: 지원 GPU/드라이버에서 실제 RayGeneration 재정렬. 일반/NRC/SHaRC 조회 경로.
  # SDK ReSTIR PT의 compute 재사용 패스는 재정렬하지 않습니다. Raster와 독립.
  # 현재는 끄는 것을 권장: 엔진 경로 추적이 inline ray query라 SER용 RayGeneration 변환 자체가 느리고(재정렬 없이도 약 +50%),
  # 방향만으로 재정렬해 이득이 없습니다. Zero Day 4K DLSS Quality+RR 측정: 꺼짐 23ms, 켜짐 89ms (2026-11-30).
  graphics.rt.ser = false # true=네이티브 SER, false=기존 compute inline-ray 경로.
  # OMM: 지원 GPU/드라이버에서 비유리 alphaMasked 재질의 실제 GPU micromap array/BLAS를 사용합니다.
  # 불확실한 경계는 기존 alpha 판정 유지. Raster에는 적용하지 않습니다.
  # 텍스처/UV 배율/alpha cutoff 변경은 재베이크; 토글/레벨 변경은 RT pipeline 재생성.
  # CPU 베이크 시간이 추가됩니다. 원본 alpha texture는 그대로 유지합니다.
  graphics.rt.omm = false # true=네이티브 OMM, false=기존 alpha 검사.
  graphics.rt.omm_level = 6 # 정수 0..8; 높을수록 미세한 판정, CPU 시간/메모리 증가.
  # OMM 배열은 재질별 최대 64 MiB; 작업 예산 초과 영역은 안전한 기존 검사로 처리합니다.
  # Mega Geometry 병용 시 alphaMasked mesh는 OMM 일반 BLAS, 다른 mesh는 CLAS 사용.
  graphics.rt.nrc = false # 실험 기능(NVIDIA NRC 신경망 간접광 캐시). gi=true, bounces>=2, sharc/restir_gi/restir_pt=false 필요.
  graphics.rt.nrc_bounds = 1024.0 # 원점 중심 학습 영역 ±extent, 1..100000 월드 단위.
  graphics.rt.nrc_threshold = 0.1 # 0.001..10. 낮으면 빠른 캐시 종료/큰 근사 오차.
  graphics.rt.nrc_iterations = 4 # 매 프레임 학습 batch 1..16, 클수록 GPU 비용 증가.
  graphics.rt.nrc_learning_rate = 0.01 # Adam 학습률 0.0001..0.01.
  graphics.rt.sharc = false # 월드 공간 간접광 캐시. gi=true, bounces>=2 필요.
  # SHaRC는 ReSTIR GI/PT를 모두 false로 하고 사용하세요 (서로 다른 간접광 추정기).
  graphics.rt.sharc_scale = 64.0 # 1..4096. 클수록 작은 캐시 셀.
  graphics.rt.mega_geometry = false # NVIDIA 네이티브 CLAS/BLAS. GPU/드라이버 지원 필요.
  # 삼각형 4096개 이상인 정적 메시(알파 테스트·발광 제외)는 클러스터 LOD 계층을 만들고, 인스턴스마다 화면 오차로 고른 클러스터로 BLAS를 다시 만듭니다.
  graphics.rt.mega_geometry_error = 1.0 # 0..16 픽셀. LOD 화면 오차(클수록 먼 물체를 더 단순하게). 0이면 전체 해상도. 스트리밍·테셀레이션은 아직 없습니다.
  graphics.rt.neural_shading = false # 실험: 학습된 BRDF(RTX Neural Shading). 개발자 모드·프리뷰 런타임 필요, 게임 시작 시 적용, DLSS 꺼짐.
  # Random-walk 피부: 닫힌 watertight opaque :skin 메시와 character=true, gi=true, restir_pt=false 필요.
  # scatter 0..1은 표면 diffuse와 체적 산란의 혼합 비중. 실제 메시 내부 자유 행로/HG/굴절/반사를 추적합니다.
  # 광원 연결은 직선 경계 근사. max steps에서 남은 경로 종료로 작은 잔여 bias가 생길 수 있습니다.
  # NRC/SHaRC는 피부 전용 lobe를 캐시에 종료하지 않고 참조 추적을 유지합니다.
  graphics.rt.hair_reconstruction = false # true로 켬: native_hair=true와 DLSS/프레임 생성 OFF 필요. 내부 폭/높이 2배, 실제 광선 4배 및 선형 HDR 2x2 재구성. 출력 각 축 8192 이하.
  # 전체 RT 장면의 추적/NRD/캐시 자원이 4배로 증가합니다. NRD 시간 누적은 고해상도 모션 가이드를 사용합니다.
  graphics.rt.native_hair = false # true로 native LSS 활성화. RTX/DXR + NVIDIA LSS 지원 GPU/드라이버, character=true 필요.
  # HairConverter로 만든 E999 및 같은 경로의 .E999.e999curves 동반 파일이 필요합니다. Legacy tube는 Raster/옵션 OFF에 유지됩니다.
  # 현재 single unskinned groom의 rigid/wind 지원. Alpha mask/glass/emission/skeletal-morph 모델은 기존 triangle 경로.
  graphics.rt.skin_random_walk = false # true로 켬. false는 기존 Burley 직접광 피부.
  graphics.rt.skin_mean_free_path = 0.003 # 0.0001..1 scene units; RGB 반경 비율 1/.45/.25.
  graphics.rt.skin_anisotropy = 0.0 # HG g: -0.9..0.9.
  graphics.rt.skin_steps = 128 # 16..256, 내부 충돌/경계 사건의 최대 반복 수.
  graphics.rt.character = true # RTXCR 피부 확산/젖은 눈 근사/원거리 헤어 BCSDF.
  # 재질 type :skin/:eye/:hair 지정 필요. Inspector 또는 skeletal.material API 사용.
  # 예: skeletal.material(object_id, 'Body', type: :skin, scatter: 0.5, wetness: 0.4)
  # EyeConverter로 닫힌 각막/방수/수정체, 홍채·열린 동공·공막 모델을 생성할 수 있습니다.
  # 광학 구조는 advanced_glass=true, bounces=8로 사용합니다. 단순 wetness 눈과 구분합니다.
  # EyeConverter output.E999 [눈 반지름(m)] [동공 반지름(m)]: 눈 .005..1, 동공/눈 반지름 .03.. .4.
  graphics.rt.texture_filtering = true # RTXTF 확률적 텍스처 필터. RR/시간 누적과 사용 권장.
  graphics.rt.texture_filter = 1 # 켰을 때 1=linear, 2=cubic, 3=Gaussian. 알파는 결정적 필터 유지.
  graphics.rt.ntc = false # 검증 중: true로 실제 GenericInt8 GPU MLP 텍스처 샘플링 활성화. 원본 텍스처 경로 + .ntc 동반 파일, libntc.dll 필요.
  # 원본과 NTC의 색 공간이 일치해야 합니다: albedo=sRGB (SDK manifest isSRGB:true), normal/roughness/metallic=Linear.
  # 알베도/노멀은 3채널 이상, 거칠기/금속도는 1채널 이상인 단일 texture group과 원본과 같은 크기가 필요합니다.
  # 신경망 출력은 원본 UNORM 0..1 재질 범위로 제한하여 NRC/광 전달에 작은 음수가 들어가지 않게 합니다.
  # Bilinear/trilinear는 1회 MLP의 확률 표본입니다. 누적/NRD 권장. Raster·NTC OFF·alpha 판정은 원본 이미지를 유지합니다.
  # NTC 디코드는 기본 RT 경로 전용 셰이더(Shaders/PureRtNtc.cso)에서만 합니다. 처음 켤 때 드라이버 셰이더 준비로 시간이 걸릴 수 있습니다.
  # SER/NRC/SHaRC가 켜진 경로와 ReSTIR PT 재사용 단계에서는 NTC 대신 원본 텍스처를 사용합니다.
  graphics.rt.ctf = false # RTXTF CTF wave 협업 확대 필터. texture_filtering=true, texture_filter=1과 함께 사용.
  # 32-lane wave에서 같은 텍스처/기본 mip/내부 UV인 조회만 협업합니다. 다른 재질·축소·wrap 경계는 scalar STF.
  # cubic/Gaussian 또는 32-lane이 아닌 GPU wave에서는 scalar STF를 사용합니다. 알파 cutout은 결정적 필터 유지.
  graphics.rt.dof = false # 얇은 렌즈 심도. true로 켠 뒤 초점/렌즈 반경 조절.
  graphics.rt.focus_distance = 6.0 # 초점 거리 0.01..10000.
  graphics.rt.lens_radius = 0.03 # 0..1. 클수록 아웃포커스 증가.
  graphics.rt.motion_blur = false # HDR 모션 벡터 블러.
  graphics.rt.shutter_fraction = 0.5 # 프레임당 셔터 비율 0..1.
  graphics.rt.advanced_glass = true # 고급 유리 투과/굴절/색 그림자. 유리 재질이 없는 씬에서는 효과가 없습니다.
  # 그림자 광선은 유리를 실제로 지날 때만 투과율을 계산합니다. 4K/DLSS Quality 갤러리 기준 약 0.7ms.
  graphics.rt.glass_dispersion = 0.0 # 색 분산 0..0.05. 0이면 분산 없음.
  graphics.rt.fog = true # 기본 RT 안개. 고급 볼륨도 fog=true 필요.
  graphics.rt.fog_density = 0.0008 # 0..1.
  graphics.rt.fog_start = 6.0 # 0..10000.
  graphics.rt.advanced_volume = false # 비균질 밀도/HG 다중 산란.
  graphics.rt.volume_height_falloff = 0.1 # 높이 감쇠 0..2.
  graphics.rt.volume_noise = 0.4 # 밀도 변화 0..1.
  graphics.rt.volume_anisotropy = 0.3 # 산란 방향성 -0.9..0.9.
  graphics.rt.volume_bounces = 3 # 볼륨 산란 깊이 1..4.
  graphics.rt.fluid = true # NVIDIA Flow 연기·불(fluid.emitter). 경로 추적: 카메라 광선이 연기를 적분(불 발광, 연기 흡수·조명 산란), 모든 그림자 광선이 연기를 통과, 불이 주변 표면을 비춤.
  graphics.rt.fluid_cell_size = 0.02 # 0.002..0.1 m. Raster와 독립적인 값.
  graphics.rt.fluid_emission = 1.0 # 0..10. 불꽃 발광과 불빛(주변 표면·연기를 비추는 빛) 배율. Flow 불 색은 HDR이라 가까운 표면이 매우 밝아질 수 있습니다.
  graphics.rt.bloom = true
  graphics.rt.bloom_strength = 0.09 # 0..2. Raster와 독립적인 값.
  graphics.rt.exposure = 0.0 # auto_exposure = true면 자동 노출 보정값(EV, -10..10): +1은 두 배 밝게. false면 수동 노출 EV(실내 1.5 부근, 밝은 야외 0 부근).
  graphics.rt.auto_exposure = true # true: 화면 밝기 히스토그램의 중간~밝은 부분(어두운 구석과 작은 하이라이트 제외)을 재서 노출을 자동 조절(Unreal 방식). exposure는 보정값(EV).
  graphics.rt.auto_exposure_speed = 1.5 # 0.1..10. 클수록 밝기 변화에 빨리 적응(1/초).
  graphics.rt.color_grading = true # true: 톤매핑 뒤 색 보정(아래 3개 값) 적용. 기본값은 약간의 대비·채도·따뜻함.
  graphics.rt.saturation = 1.1 # 0..2. 1 원본, 0 흑백.
  graphics.rt.contrast = 1.1 # 0.5..2. 중간 회색 기준 대비.
  graphics.rt.temperature = 0.05 # -1(차갑게)..1(따뜻하게). 밝기는 유지.
  # 지역 노출(Unreal Local Exposure 방식, RT 전용): 화면을 1/8..1/64 크기로 줄인 밝기와 비교해 중간 회색보다 어두운 영역(그늘·골목)은 대비를 strength만큼,
  # 밝은 영역은 그 절반만큼 줄입니다. 세부 질감은 유지되고 최대 ±2 EV. 밝은 하늘 옆 어두운 벽은 더 작은 단계를 써서 경계 번짐을 줄입니다. 4K에서 약 0.1 ms.
  graphics.rt.local_exposure = true # true로 켬. false면 전역 노출만.
  graphics.rt.local_exposure_strength = 0.4 # 0..1. 0 = 효과 없음, 0.4 = 중간 회색보다 4 EV 어두운 그늘이 약 1.6 EV 밝아짐(밝은 쪽은 절반만 눌림).
  graphics.rt.wind = true # RT 씬의 바람 변형.
  # 물리 기반 하늘·태양(RT 전용). false면 기존 단색 그라디언트 하늘. 켜면 낮 야외가 크게 밝아지므로 auto_exposure=true 또는 exposure 0 부근을 권장합니다.
  # 하늘은 다중 산란(Hillaire 2020)과 지면 반사율 0.3을 포함해, 맑은 날 그늘이 받는 하늘빛이 수평면 기준 태양의 약 9%(정오)~20%(오후 5시)입니다(이전 약 6%라 그늘이 거의 검었음).
  graphics.rt.sky = true # true: 레일리/미 산란 하늘 + 태양 광원(부드러운 그림자, 안개 빛줄기). false면 hdri_map 또는 단색 그라디언트 하늘. 기본 조명 2개는 씬 설정에서 끌 수 있습니다.
  graphics.rt.time_of_day = 10.0 # 0..24시. 실행 중 매 프레임 바꾸면 낮/밤 순환(바꿀 때 하늘 LUT를 약 1 ms 동안 다시 계산).
  graphics.rt.sun_azimuth = 0.0 # 0..360도. 태양 경로 회전(0이면 +Z가 북쪽, +X가 동쪽).
  graphics.rt.latitude = 40.0 # -89..89도. 태양 고도(정오 높이)를 정합니다.
  graphics.rt.sun_intensity = 1.0 # 0..100. 태양·하늘 밝기 배율.
  graphics.rt.sky_haze = 1.0 # 0..10. 대기 에어로졸(뿌연 정도, 해 주변 광륜).
  graphics.rt.sun_size = 0.53 # 0.1..5도. 태양 겉보기 지름. 클수록 그림자 가장자리가 부드러움.
  graphics.rt.clouds = 0.0 # 0..1. sky = true일 때 구름 덮임 정도. volumetric_clouds = true면 입체 구름층, false면 하늘 텍스처에 그린 평면 구름(1024x512, 바꿀 때 CPU 수 ms, 그림자 없음).
  graphics.rt.day_of_year = 125.0 # 1..366. 날짜(계절): 태양 적위(±23.44도), 달 위상(29.53일 주기). graphics.season = :summer 등으로도 지정.
  graphics.rt.moon = true # 밤에 달빛이 태양 슬롯을 대신함(부드러운 그림자, 산란된 달밤 하늘). 밤 자동 노출은 1.5 EV 어둡게 유지해 밤처럼 보임.
  graphics.rt.stars = 1.0 # 0..2. 카메라 광선·거울 반사에 픽셀 단위 별, 하늘 텍스처에 은하수. 밤에는 하늘 텍스처가 1024x512로 커짐.
  graphics.rt.day_length = 0.0 # 0..1440분. 게임 하루 길이. >0이면 하늘을 0.5초마다 다시 계산(CPU 수 ms).
  graphics.rt.rain = 0.0 # 0..1. 내리는 비. 지붕 판정은 위쪽 광선(ray query)으로 함. graphics.weather = :rain 등으로 한꺼번에 지정.
  graphics.rt.snow = 0.0 # 0..1. 내리는 눈송이.
  graphics.rt.wetness = -1.0 # -1..1. -1 = 비를 따라 자동, 0..1 = 직접 지정.
  graphics.rt.snow_cover = -1.0 # -1..1. -1 = 눈을 따라 자동, 0..1 = 직접 지정.
  graphics.rt.puddles = 0.6 # 0..1. 물웅덩이 양.
  graphics.rt.lightning = 0.0 # 0..1. 폭풍 번개(raster.lightning과 같음). 번쩍임이 하늘 빛(경로 추적 간접광)과 구름 속을 밝히고, 지평선까지 갈라지는 줄기를 그림.
  # 입체 구름(RT 전용, Horizon Zero Dawn 방식): 고도 1500~3300 m 구름층을 카메라 광선과 거울 반사에서 레이마칭하고, 햇빛에 구름 그림자를 줍니다.
  # 구름 그림자는 직사광, 안개(fog) 산란, ReSTIR에 모두 적용됩니다(태양 쪽 그림자 광선에 구름 투과율을 곱함). clouds > 0이어야 보입니다. 하늘이 보이는 픽셀마다 40단계 레이마칭이라 하늘이 넓은 화면일수록 무겁습니다(성능 수치는 아직 측정 전).
  # 켜면 하늘 텍스처에는 구름을 그리지 않아 흐린 날 하늘빛(간접광)은 맑은 하늘 기준입니다.
  graphics.rt.volumetric_clouds = true # true: 입체 구름 + 구름 그림자. false: 기존 평면 구름.
  graphics.rt.cloud_density = 1.0 # 0..4. 구름 밀도(두껍고 어두운 구름일수록 큼).
  graphics.rt.cloud_wind = 8.0 # 0..100 m/s. 구름이 흐르는 속도(wind = true일 때 시간 진행).
  graphics.rt.cloud_shadow = 0.8 # 0..1. 구름 그림자 세기. 0이면 그림자 없음.
  # 룩·필름(RT 전용): 톤매핑 앞뒤의 색과 빛 스타일. 프로젝트 화면 분위기를 한 줄로 바꿀 때 씁니다.
  graphics.rt.look = :natural # :natural(기존 화면) / :vivid(양지 따뜻·음지 청록, 밝은 쪽 확장) / :daylight / :summer(밝고 가벼운 한낮) / :golden_hour(저녁 전 따뜻한 빛) / :teal_orange(영화 청록·주황) / :bleach_bypass(색 빠진 강한 대비) / :cross_process(밝은 쪽 황록·어두운 쪽 파랑) / :game(선명하고 어두운 곳이 잘 보임).
  graphics.rt.film = :none # 필름 색 스타일: :none / :portra(부드럽고 따뜻한 피부) / :ektar(선명) / :vision3(차갑고 부드러운 영화 필름) / :velvia(고채도) / :provia(깨끗한 중립) / :eterna(차분한 저채도) / :split_tone(밝은 쪽 따뜻·그늘 차갑게). 각 필름의 공개 설명을 근사한 값.
  graphics.rt.film_strength = 1.0 # 0..1. 필름 스타일을 원본과 섞는 비율.
  graphics.rt.film_grain = 0.0 # 0..1. 필름 그레인(중간 밝기에서 가장 강함, 매 프레임 변함). camera = true면 ISO가 높을수록 커짐.
  # 물리 카메라(RT 전용): camera = true면 조리개·셔터·ISO가 심도(lens_radius 대신 초점거리/2N), 모션블러(shutter_fraction 대신 셔터 x 60fps), 그레인을 정합니다.
  # auto_exposure = true면 밝기는 자동 노출이 정하고(조리개 우선), false면 EV100 수동 노출: f/16·1/100초·ISO 100 = exposure 0(맑은 낮). f/2.8·1/60초·ISO 100은 약 +5.7 EV(실내).
  graphics.rt.camera = false # true로 켬. 심도·모션블러는 dof / motion_blur = true일 때만 보입니다.
  graphics.rt.aperture = 2.8 # f/0.7..32. 작을수록 배경이 흐리고(심도) 밝음.
  graphics.rt.shutter_speed = 0.0166667 # 1/16000..30초(0.0166667 = 1/60초). 길수록 모션블러가 길고 밝음. 스크립트에서 1/60처럼 정수끼리 나누면 0이 되어 거부되니 1.0/60처럼 씁니다.
  graphics.rt.iso = 100.0 # 25..409600. 높을수록 밝고 그레인이 커짐.
  graphics.rt.focal_length = 35.0 # 4..1200 mm. 조리개 지름(초점거리/조리개)을 정합니다. 화각은 카메라 FOV가 정합니다.
  graphics.rt.aperture_blades = 0 # 0 = 원형 보케, 3..16 = 조리개 날 수(다각형 보케).
  # 렌즈(RT 전용): 실제 렌즈의 성격. 비네팅(cos^4 자연 감광 + 기계적 가림, 조리개를 열수록 강함), 방사 왜곡(Brown 모델, 화면을 채우도록 확대), 배율 색수차,
  # 화면 가장자리 고양이 눈 보케(광학 비네팅), 렌즈 플레어(밝은 곳이 화면 중심을 지나 반사된 고스트와 헤일로), 아나모픽 가로 줄.
  graphics.rt.lens = :none # :none(깨끗한 기존 화면) / :modern(약한 비네팅·플레어) / :vintage(소용돌이 보케, 따뜻한 플레어, 강한 비네팅) / :anamorphic(세로 타원 보케, 파란 가로 줄) / :wide(배럴 왜곡) / :fisheye(강한 배럴 왜곡).
  graphics.rt.lens_flare = 1.0 # 0..2. 렌즈 플레어·가로 줄 세기(lens가 :none이면 효과 없음).
  # HDR 출력(RT 전용): Windows 설정에서 HDR이 켜진 모니터일 때만 동작하고, 아니면 SDR을 유지합니다. Raster로 바꾸면 SDR로 돌아갑니다.
  graphics.rt.hdri_map = "" # sky = false일 때 이 HDRI 파노라마("Assets/....hdr" / ".exr", 2:1)가 하늘(배경·간접광)이 됨. "" = 기본 그라데이션. 1024x512로 변환.
  graphics.rt.hdri_intensity = 1.0 # 0..10. HDRI 밝기.
  graphics.rt.hdri_rotation = 0.0 # 0..360도. HDRI 회전.
  graphics.rt.hdr = false # true: scRGB(FP16 선형) 스왑체인으로 하이라이트를 SDR 흰색 이상으로 표시. 게임 UI·에디터 오버레이는 paper white 밝기로 합성.
  graphics.rt.hdr_paper_white = 200.0 # 80..500 nits. SDR 흰색(UI 포함)의 밝기.
  graphics.rt.hdr_peak = 1000.0 # 400..10000 nits(paper white 이상). 모니터 최대 밝기에 맞추세요.

  # DLSS 4.5 (DLSS 5 제외). GPU 지원 여부는 에디터 상태 표시에서 확인하세요.
  # 게임 내보내기는 스크립트가 켜지 않은 DLSS SR/RR/FG와 NRC 런타임을 넣지 않습니다(false가 아닌 값 대입, 변수 포함 시 포함).
  graphics.rt.dlss = true # true=DLAA/SR 사용, false=네이티브 해상도. 지원하지 않는 GPU는 네이티브로 동작합니다.
  # 기본 조합(4K 출력, RTX 5090 갤러리): DLSS Quality+RR, ReSTIR DI/GI, RTXTF, 고급 유리 약 79fps. 이전 기본값보다 노이즈가 크게 적습니다.
  graphics.rt.dlss_quality = :quality # :dlaa / :quality / :balanced / :performance / :ultra_performance.
  graphics.rt.transformer_model = true # true=:auto, false=DLSS 3 CNN. rt.dlss_model이 있으면 그 값이 우선.
  graphics.rt.dlss_model = :auto # SR 모델 세대: :auto(RTX 40/50은 4.5, RTX 20/30은 4), :dlss45(Transformer M, Ultra Performance L), :dlss4(Transformer K, RTX 20/30에서 더 가벼움), :dlss3(CNN E, DLAA/Ultra Performance F, deprecated). RR은 항상 Transformer F.
  graphics.rt.frame_generation = false # 프레임 생성. Run에서만 동작, 지원 GPU 필요.
  graphics.rt.frame_multiplier = 2 # 켰을 때 2 / 3 / 4. 꺼두면 실제 배수는 1.
end
```

## 스크립트 옵션 없이 동작하는 기능

```ruby
# ==================== 참고: 스크립트 옵션 없이 동작하는 기능 ====================
# 아래는 설명만 있습니다. 위 configure_graphics 줄처럼 켜고 끄는 값이 아니며, 조건이 맞으면 자동으로 동작합니다.
# NTC는 원본과 같은 크기·단일 채널 그룹의 .ntc 동반 파일로 실제 GenericInt8 RT 재질을 조회합니다. 통합 검증 중이며 일반 실행은 성공 조회 진단 집계를 생략합니다.
# NTC RT 재질 연결은 GPU/자산/배포 검증 중입니다. Neural Shading은 아래 rt.neural_shading(실험)을 보세요. Docs/NTC.md 참고.
# NTC 추론을 모든 RT 셰이더에 넣으면 드라이버 셰이더 준비가 수 시간 걸렸습니다. 이제 NTC는 별도 기본 경로 셰이더에만 컴파일됩니다.
# RTX Neural Shading(실험, RT 전용): graphics.rt.neural_shading = true면 RTXNS 1.5.0의 학습된 Disney BRDF(FP16 MLP, 협동 벡터)가 로컬 조명 직접광의 BRDF를 대신합니다.
# 조건: Windows 개발자 모드, 포함된 DirectX Agility 1.721.3-preview 런타임(bin/D3D12Preview), 게임 실행 시작 시 적용(에디터 Run은 기존 장치를 유지하므로 GameLauncher/Engine.exe에서만).
# 이 장치에서는 DLSS를 쓰지 않습니다. 조건이 안 맞으면 기존 BRDF로 실행하고 상태 줄에 이유를 표시합니다. Docs/NeuralShading.md 참고.
# 개발 전용: 프리뷰 런타임은 에디터 키트에만 들어 있고 게임 내보내기에는 포함되지 않습니다. 출시한 게임에서는 자동으로 기존 BRDF를 씁니다.
# 텍스처 BC7 압축(스크립트 옵션 없음, Raster/RT 공통): 에디터가 불러온 PNG/JPG/BMP를 백그라운드에서 <원본>.<srgb|linear>.bc7.dds로
# 굽습니다(GPU 인코더, 텍셀당 4→1바이트, 원본과 같은 밉). 원본보다 오래된 파일은 무시하고 원본을 씁니다. 가로·세로가 4의 배수가 아니면
# 압축하지 않습니다. 게임 내보내기는 대기 중인 굽기를 기다린 뒤 최신 파일만 포함합니다. 환경 변수 E999_TEXTURE_COOK=0으로 끕니다.
# 재질 이미시브/AO 맵(RT, 스크립트 옵션 없음): GLB의 emissiveFactor×KHR_materials_emissive_strength, emissiveTexture(sRGB),
# occlusionTexture(R 채널, strength 0..1)를 E999 v5로 가져옵니다. 이미시브 맵은 직접 보이는 면과 광원 샘플링(NEE/ReSTIR DI/PT)에 모두
# 적용되고, AO는 간접 확산광에만 곱합니다(직접광은 그대로). Raster 프로필도 두 맵을 씁니다(이미시브 색 x 맵, AO는 환경/앰비언트 항에만).
# 파티클(그래픽 옵션 없음): physics.particle_system / emit_particles로 만든 PhysX GPU PBD 입자는 두 렌더러 모두 입자당 팔면체로 그립니다
# (RT는 매 프레임 BLAS를 새로 빌드). emissive 입자는 빛나 보이지만 광원으로 샘플링되지 않습니다. stains: true 입자(피·페인트·진흙)는
# 멈춘 곳에 자국(64개, 마름)을 남기고, physics.water(visible: true)는 파도·물결이 있는 수면을 그립니다. Docs/GameSystems.md 참고.
# 투영 데칼(RT, 그래픽 옵션 없음): 에디터 Scene 패널의 Decal 노드. 상자 안의 표면에 로컬 -Y 방향으로 Albedo/Normal 맵과 색·거칠기·금속도를 칠합니다(64개까지). Raster는 그리지 않습니다.
# 클리어코트·시인(RT, 그래픽 옵션 없음): GLB의 KHR_materials_clearcoat(계수, 거칠기)와 KHR_materials_sheen(색, 거칠기)을 E999 v6로 가져옵니다.
# 장면에 이런 재질이 있을 때만 전용 셰이더(PureRtLobes)를 써서, 없는 장면의 성능은 그대로입니다. SER/NRC/SHaRC/ReSTIR PT/NTC 경로와 Raster는 기본 재질로 그립니다.
# 지형(그래픽 옵션 없음): .e999terrain 모델은 RT에서 스플랫(RGBA) 가중치로 레이어 최대 4개의 알베도·노멀·거칠기를 섞습니다.
# Raster는 스플랫과 레이어 평균색으로 구운 매크로 컬러 맵(최대 1024²)만 그립니다. 에디터 Assets > New terrain..., Docs/GameSystems.md 참고.
# 텍스처 스트리밍(스크립트 옵션 없음): 에디터 편집 중에는 텍스처를 백그라운드 스레드에서 읽고 프레임당 약 4 ms 예산으로 GPU에 올립니다.
# 도착 전에는 재질 색으로 보입니다. 알파 테스트 albedo는 OMM 때문에 즉시 로드합니다. Play 시작 시 첫 씬은 모든 텍스처를 기다린 뒤 시작합니다.
# Mega Geometry 클러스터 LOD(graphics.rt.mega_geometry = true, mega_geometry_error 0..16 픽셀): 삼각형 4096개 이상의 정적 메시는
# 인스턴스마다 카메라 거리에 따른 클러스터 단계를 고르고 BLAS를 다시 만듭니다(프레임당 최대 64개). 0이면 전체 해상도.
# 스킨·모프·바람·알파 마스크·이미시브·LSS·파티클 메시는 전체 해상도입니다. 스트리밍·테셀레이션은 아직 없습니다. Docs/MegaGeometry.md 참고.
# 유체(NVIDIA Flow 2, Engine999 D3D12 백엔드): fluid.emitter('torch', position: [0,1,0], radius: 0.15, velocity: [0,2,0], temperature: 0.5, fuel: 0.8, smoke: 0, rate: 2)
# (반지름 0.01..10 m, 속도 1000 m/s 이하, 온도·연료·연기 0..10, rate 0..100, 최대 32개), fluid.remove('torch'), fluid.clear. 연료가 타며 불과 연기를 만들고 열이 +Y로 띄웁니다.
# 물리 바디가 있는 큐브·구 객체는 연기를 막는 충돌체입니다(최대 256개). Run에서만 시뮬레이션합니다(Pause 중에는 멈춘 채 표시). graphics.raster.fluid / graphics.rt.fluid = false면 시뮬레이션을 해제하고 그리지 않습니다(다시 켜면 빈 상태에서 시작). Docs/FlowD3D12.md 참고.
# 높이(시차) 맵(Raster, 그래픽 옵션 없음): 에디터 인스펙터의 Height map(R 채널, 흰색=높음)과 Height scale(UV 단위 깊이 0..0.2, 기본 0.04).
# Raster와 RT 모두 시차 차폐 매핑(8..32단계)으로 셰이딩 UV만 옮깁니다(깊이·윤곽·그림자는 그대로). RT는 카메라·반사·GI 광선이 맞은 모든 지점에 적용하고 접선은 삼각형 UV로 구합니다.
# GLB 가져오기(E999 v8)는 불투명 재질의 노멀 맵을 적분해 높이 맵과 깊이(UV 0.004..0.03)를 자동으로 만듭니다(알파 테스트·블렌드 재질 제외). 끄려면 E999_CONVERT_HEIGHT=0.
# 옛 v7 이하 모델은 다시 가져오면 적용되고, 인스펙터 Height map/scale로 바꾸거나 scale 0으로 끌 수 있습니다.
# 정점 탄젠트(Raster/RT 공통, 그래픽 옵션 없음): GLB를 가져올 때 TANGENT가 없으면 MikkTSpace로 만들어 E999 v7에 저장합니다. 노멀 맵은
# 정적 메시에서 이 탄젠트를 쓰고(굽기 프로그램과 같은 기준), 스킨·모프·바람·옛 v6 이하 파일은 기존처럼 UV 미분으로 계산합니다. 옛 모델은 다시 가져오면 적용됩니다.
# 머티리얼 그래프(Raster/RT 공통, 그래픽 옵션 없음): Assets > New material graph...로 .e999matgraph 노드 그래프를 만들고 인스펙터 Material graph로
# 지정합니다. 장면을 불러올 때 CPU가 알베도·노멀·거칠기·금속·이미시브·AO·높이 슬롯으로 굽습니다(16..4096², 기본 512). Docs/MaterialGraph.md 참고.
# Native LSS와 실제 4개 광선 HDR 재구성/NRD 모션 누적을 검증했습니다. DLSS/FG 병용 확대와 skeletal groom은 현재 지원 범위 밖입니다.
```

## 졸업영상 및 오프라인 PT 출력

Windows 개발 빌드와 D3D12 PT를 지원하는 NVIDIA RTX가 필요하다. 프로젝트를 저장한 뒤 에디터의 **Project → Cinema Render Queue...** 를 연다. C++/Qt 렌더 큐가 에디터와 같은 폴더의 Engine.exe를 실행한다.

1. 에디터의 Assets에서 New cutscene...을 선택한다. 카메라, 조명과 물체의 키를 편집하고 Save 후 Run in game으로 구도를 확인한다. 한 컷은 프로젝트의 Assets/Cutscenes 아래에 저장한다.
2. 사진은 Photo to GLB로 변환한 뒤 에디터의 Assets로 가져온다. 원본 비율의 높이 1인 평면이다. 조명을 받으므로 배치한 후 밝기와 방향을 확인한다. 선택한 평면에 Sequencer 키를 추가하면 움직일 수 있다.
3. Project에서 .e999project, Cutscene에서 .e999seq, Output에서 출력 상위 폴더를 고른다. 같은 이름의 컷은 서로 다른 출력 폴더를 사용한다. Add shot으로 여러 컷을 넣고 Render queue를 누른다. 각 컷의 프레임 수는 duration × FPS를 올림한다. 180초를 24 FPS로 출력하면 4,320장이다.
4. 먼저 960x540, 8 samples로 동선과 길이를 확인한다. 최종본은 3840x2160, 24 FPS, 4096 samples를 출발점으로 쓰고 노이즈가 많은 컷만 8192 이상으로 올린다. 시간은 대체로 샘플 수에 비례하므로 먼저 1~3장을 비교한다. 8K는 메모리 여유가 필요하다. 타일 분할은 지원하지 않는다.
5. PNG는 엔진이 색 보정한 8비트 SDR이다. EXR은 PT 누적 버퍼의 선형 RGBA를 half float로 저장한다. 화면의 노출, 톤 매핑, Bloom 등 최종 후처리와 같은 모양을 기대하면 안 된다. Premiere에서 첫 파일을 이미지 시퀀스로 불러와 같은 FPS를 지정한다. 두 형식 모두 소리와 UI 레이어(자막, 페이드, 레터박스)는 제외한다. 편집 시 별도로 합성한다.
6. Stop after shot은 현재 컷 완료 후 멈춘다. 즉시 중단하려면 엔진 창에서 Esc를 누른다. 동일 설정으로 Resume existing job을 선택해 다시 추가한다. 시작부터 장면을 재생하되 완료 파일은 건너뛴다. cinema.txt는 경로와 설정만 비교한다. 장면, 스크립트, 에셋 변경 시 반드시 새 폴더를 사용한다. 손상된 파일은 따로 옮긴 뒤 재개한다. 무작위 이벤트나 외부 입력의 동일성은 보장하지 않는다.

### 명령행

```powershell
.\out\build\x64-Release\bin\Engine.exe --project "D:\Film\Film.e999project" --sequence Intro --cinema "D:\Frames\Intro" --size 3840 2160 --fps 24 --frames 4320 --samples 4096 --exr
```

- --sequence는 확장자를 제외한 이름이다. 생략하면 프로젝트 자체 카메라를 사용한다. 장면 전환은 컷별로 나눈다.
- --cinema는 새 폴더 또는 빈 폴더를 지정한다. --resume은 동일 작업을 재개한다. --exr을 빼면 PNG다.
- --size는 가로 64..7680, 세로 64..4320이다. --fps는 10..120, --frames는 1..999999, --samples는 1..65536이다. CLI 기본값은 3840×2160, 24 FPS, 4320장, 4096회다. CLI는 컷 길이와 별개로 지정한 장수를 출력한다.
- 렌더링 중에는 기존 프로젝트 설정을 저장하지 않고 PT, GI, 8 bounces, native 해상도, FP32 누적을 사용한다. 자동 품질, DLSS 업스케일링, 프레임 생성, NRD, ReSTIR DI/GI/PT, NRC, SHaRC를 끈다. 샘플 수는 고정한 장면의 렌더 반복 횟수다. 셔터 시간 구간을 나눠 움직임을 샘플링하지 않는다.
- PNG에서 NVIDIA DLAA (PNG)를 체크하거나 --dlaa를 추가하면 지원되는 NVIDIA RTX GPU와 드라이버에서 네이티브 해상도로 누적한 빛에 DLAA를 적용한다. 기본값은 꺼짐이다. 프레임마다 이력을 초기화한다. 얇은 선과 반사 디테일이 부드러워질 수 있으며 추가 GPU 시간이 든다. 초기화나 평가 실패 시 옵션을 끄고 새 폴더에서 다시 시도한다. EXR beauty는 선형 누적 원본이므로 --exr과 --dlaa를 함께 쓸 수 없다. EXR passes는 PNG와 함께 쓸 수 있다. Resume 시 DLAA 설정과 샘플 수가 같아야 한다.
- 1.5.2에서 NVIDIA Ray Reconstruction을 체크하거나 --rr을 추가하면 RTX GPU와 호환 드라이버, Streamline 및 DLSS RR 런타임으로 프레임당 마지막 샘플에서 한 번 재구성한다. 기본은 꺼짐이다. 1024 samples로 먼저 비교한다. --dlaa와 동시 선택할 수 없으며 RR도 출력과 동일한 해상도를 쓴다. 이력은 프레임마다 초기화되므로 시간축 노이즈 제거와 동일한 효과를 보장하지 않는다. 미지원 또는 평가 실패 시 작업을 중단한다. Resume 시 RR 설정을 유지한다.
- RR은 PNG와 EXR beauty에 적용한다. EXR은 톤 매핑 전 선형 RGBA16F 재구성 결과를 사용하고, 별도 합성 패스는 원본을 유지한다. 원본 FP32 누적 결과가 필요하면 RR을 끈다. E999_TEST_CINEMA_RR=1로 CinemaQueueSmoke의 RTX 전용 EXR 검증을 활성화한다.
- 검증은 Release에서 CinemaQueueSmoke 타깃을 빌드한 뒤 `ctest --test-dir out/build/x64-Release -R "^CinemaQueueSmoke$" --output-on-failure`로 실행한다.

### 컷 일부만 다시 렌더링하기

Start와 End (incl.)는 0부터 세며 양 끝을 포함한다. End를 비우면 컷의 마지막 프레임까지 출력한다. 예를 들어 24 FPS에서 1초부터 2초 직전까지는 24–47이다. CLI에서는 --frames에 전체 길이를 지정하고 --start-frame 24 --end-frame 47을 추가한다. 앞 프레임의 시뮬레이션과 카메라를 처음부터 한 번씩 재생하므로 중간부터 시작해도 파일 번호는 원래 타임라인을 따른다. 렌더 속도와 무관하게 Ruby, 물리, 애니메이션, 카메라 흔들림, 날씨는 고정 간격으로 진행한다. Ruby의 기본 난수 시드는 999다. GPU 물리나 외부 입력까지 비트 단위로 같다는 보장은 없다.

Sequencer의 Shot 또는 Rail에서 Add focus pull / Add FOV keys를 누른 후 시작값과 끝값을 입력한다. 초점은 0.05–10000 m, FOV는 10–120도다. 샷의 ease에 맞춰 두 값이 변한다. 렌더 큐의 Lens radius는 비워두면 프로젝트 설정을 따른다. 0은 DOF 끄기, 0 초과 1 이하일 때 DOF가 켜진다. 0.03부터 확인한다. CLI는 --lens-radius 0.03을 사용한다. 조리개 F값과 단위가 다르다.

### 합성 패스

EXR passes 또는 --passes를 켜면 Beauty는 기존 폴더에 저장하고 다음 하위 폴더에 같은 번호의 EXR을 쓴다. 합성 프로그램에서 데이터 패스는 색 보정을 끄고 읽는다. 별도 핀홀 광선으로 픽셀 중앙을 한 번 검사하므로 경계는 이진 마스크이며 DOF, 반투명 재질의 투과율, 모션 블러는 포함하지 않는다.

| 폴더 | 데이터 |
| --- | --- |
| Depth | 32비트. 카메라 전방 축 깊이, 배경 0 |
| Normal | 월드 공간 음수 포함 XYZ 법선 |
| ObjectID | 32비트. RT 메시 파트 인덱스 + 1, 배경 0. 장면 구성이 바뀌면 번호도 달라질 수 있다 |
| Alpha | RGB에 기록한 전경 1, 배경 0 마스크. Beauty의 알파 채널은 불투명하다 |
| Motion | RG에 현재 위치에서 이전 프레임으로 향하는 픽셀 변위. 오른쪽과 아래쪽이 양수. 첫 프레임은 0 |
| Emission | 첫 표면 자체 발광 RGB. 간접광과 Bloom 제외 |

### 영상 스크린과 타이틀

- Title to GLB는 Windows 맑은 고딕으로 어두운 바탕의 흰 글자 모델을 만든다. 에디터로 가져와 배치한다. 실시간 자막은 아니다.
- Decode video로 로컬 영상과 빈 폴더를 고른다. Windows Media Foundation에서 지원하는 영상의 첫 비디오 트랙을 선택한 FPS로 변환해 frame_000000.png부터 저장한다. 음성은 포함되지 않는다. 변환 중 같은 버튼을 다시 누르면 중단되며 이미 쓴 파일은 남는다.
- 첫 장을 Photo to GLB로 변환해 가져온 뒤 오브젝트 이름을 예를 들어 Screen으로 지정한다. Screen object에 그 이름을 입력하고 Frames에 변환 폴더를 지정한다. Add shot으로 등록한다. CLI는 --screen Screen "D:\Film\frames"를 추가한다.
- 한 컷에 한 개의 이름이 고유한 메시를 지정한다. 재생은 컷의 0번 프레임에서 시작하며 끝나면 마지막 이미지를 유지한다. 직접 만든 동일 규격 PNG 시퀀스도 사용할 수 있다. 해당 메시의 모든 파트에 albedo로 적용하므로 조명 영향을 받는다. 이 동적 교체는 오프라인 렌더 전용이다.
