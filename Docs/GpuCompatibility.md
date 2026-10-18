# GPU 호환성

엔진은 항상 고성능 GPU(`DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE`)를 쓴다. 다른 그래픽카드에서 시험하려면 그 카드를 고성능 GPU로 꽂고 아래 도구를 실행한다.

## 최소 요구

- D3D12 기능 수준 12_0(GTX 900/10, RX 400 이후, Intel Xe 이후). Raster는 SM 5.1, Flow는 SM 6.0이다.
- Standalone RT: DXR 1.1과 SM 6.5. 없으면 게임은 Raster로 실행한다.

## NVIDIA가 아니거나 오래된 GPU에서의 동작

| 기능 | 없을 때 |
|---|---|
| DLSS SR/RR/FG, Reflex | Streamline이 장치를 붙이지 못하거나 기능이 없으면 DLSS만 꺼지고 장치는 그대로다(2026-10-19부터 `slSetD3DDevice` 실패도 비치명적). FG는 RTX 40 이후, RR/SR은 RTX 20 이후 |
| PhysX GPU | CPU dynamics로 자동 전환 |
| SER, OMM, LSS, Mega Geometry, NRC | NVAPI/CUDA 검사 후 그 기능만 끈다 |
| ReSTIR PT, SHaRC | native 16-bit 연산이 없으면 그 기능만 끈다 |
| RT 렌더러 생성 실패 | Raster로 실행 |
| RT 설정 적용 실패(Run) | 2026-10-19부터 게임을 끝내지 않고 Raster로 실행 |
| RTXTF 협업 필터 | wave 32가 아니면(AMD wave64) 일반 필터 |
| Neural Shading | 프리뷰 런타임이 없으면(출시 게임) 기존 BRDF |

`Engine.exe`는 `NRC_D3D12.dll`, `omm-lib.dll`을 지연 로드하고 CUDA 드라이버(`nvcuda.dll`)를 정적으로 가져오지 않으므로 AMD·Intel PC에서도 실행된다.

AMD·Intel은 아직 실제 기기에서 시험하지 않았다(대체 경로만 구현).

## 점검 도구

```
powershell -ExecutionPolicy Bypass -File Tools\GpuCompatibility.ps1
```

1. `GpuCompatibilityReport.exe`가 게임과 같은 방식으로 장치를 만들고 지원 기능을 `caps.json`에 기록한다.
   - 기능 수준, SM, DXR, wave 폭, 16-bit, 메시 셰이더
   - SER/OMM/LSS/Mega Geometry, DLSS SR/RR/FG
   - PhysX GPU/CPU 실제 실행, Flow 장치, RT 렌더러 생성, Neural 프리뷰
2. 그 GPU에 해당하는 CTest 그룹만 16 GB 상한·백그라운드 모드로 실행한다. 해당하지 않는 그룹은 실패가 아니라 "이 GPU에서 지원하지 않음"으로 적는다.
3. 결과는 `out/build/gpu-compat/<GPU>-<시각>/`에 남는다(`summary.md`, `caps.json`, `tests.xml`, `ctest.log.out`).

`-CoreOnly`는 Raster·에디터·CPU 물리·게임 패키지 그룹만 돌린다.

## 시험 기록

| GPU | 날짜 | 결과 |
|---|---|---|
| RTX 5090 (Blackwell) | 2026-10-19 | 기능 보고: 모든 기능 지원. `-CoreOnly` 22/22 통과 |
