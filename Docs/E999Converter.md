# GLB → .E999 변환 도구

`E999Converter.exe`는 Blender에서 내보낸 GLB 모델(정적 모델과 스켈레탈 캐릭터)을 엔진용 `.E999`와 PNG 텍스처로 변환한다. 에디터 Assets 패널의 **Import…**는 GLB를 고르면 이 변환을 자동으로 한다.
Windows 전용 C++ 도구이며 GPU 없이 변환할 수 있다. cgltf 1.15(MIT)를 프로젝트에 포함했다.

## 사용법

1. Blender에서 정적 모델을 준비한다.
2. glTF 2.0 내보내기에서 GLB(Binary)를 선택하고 텍스처를 포함한다.
3. 메시 압축(Draco)은 끈다. 정적 소품·건물은 애니메이션도 끄고, 캐릭터는 리그·웨이트·클립을 함께 내보낸다. 기본 Metallic/Roughness 재질(Principled BSDF)을 사용한다.
4. 프로젝트를 빌드한 뒤 PowerShell에서 실행한다.

```powershell
.\out\build\x64-Debug\bin\E999Converter.exe "C:\Models\Chair.glb" "C:\Models\Export\Chair.E999"
```

결과:

```text
Export/
  Chair.E999
  Chair_textures/
    texture_0.png
    texture_1.png
```

텍스처가 없으면 텍스처 폴더도 생성하지 않는다. 모델 파일과 텍스처 폴더를 함께 옮긴다.
이미 같은 출력 파일이나 텍스처 폴더가 있으면 덮어쓰지 않고 실패한다. 새 이름이나 빈 출력 위치를 사용한다.
변환은 임시 폴더에서 준비한 뒤 완료된 파일을 옮긴다. 원본 GLB는 수정하지 않는다.
`--help`로 사용법을 볼 수 있다. 종료 코드는 성공 0, 변환 실패 1, 잘못된 명령 형식 2이다.

```powershell
.\out\build\x64-Debug\bin\E999Converter.exe --help
```

엔진에 넣을 때는 생성 파일을 에셋 폴더에 복사하고 로드할 경로를 지정한다.
변환 도구 자체가 현재 데모 장면이나 CMake 에셋 목록을 자동 변경하지는 않는다.

```cpp
auto loaded = e999::ModelLoader::Load(device, commandContext, modelPath);
for (const auto& object : loaded.GetObjects())
    scene.Add(object);
```

## 지원 범위

- GLB 2.0, 단일 내장 바이너리 버퍼, 선택된 기본 씬. 기본 씬이 없으면 첫 씬을 사용한다.
- TRIANGLES 메시, 8/16/32비트 인덱스, 인덱스 없는 메시, 인터리브 정점.
- 위치, 노멀, UV0, 정점 색상, 접선. 노멀이 없으면 삼각형별 평면 노멀을 생성한다.
- PBR base color, roughness, metallic, normal strength, OPAQUE/MASK/BLEND, 양면 재질.
  BLEND는 Raster에서 정렬된 알파 블렌딩으로 그리고, 그림자와 RT에서는 0.5 기준 알파 테스트(잘라내기)로 처리한다.
- 발광(emissiveFactor × KHR_materials_emissive_strength 0..1000, sRGB 발광 텍스처). RT에서는 광원으로도 샘플링한다.
- AO 텍스처(occlusionTexture, R 채널), 클리어코트·시인·이방성(KHR_materials_clearcoat / sheen / anisotropy)의 계수와 텍스처. 텍스처는 재질마다 한 장씩으로 묶는다(E999.md v9). 클리어코트 노멀 맵(clearcoatNormalTexture)은 scale을 적용해 coat 맵의 BA 채널에 넣는다(E999.md v10).
- 스킨·뼈 애니메이션·모프(스켈레탈 모델은 GLB 하나에 스켈레톤 하나, 뼈를 포함한 노드 256개까지, 정점당 뼈 4개, 파트당 모프 12개). 같은 뼈를 같은 바인드 포즈로 쓰는 스킨 여러 개(VRoid의 몸·얼굴·머리)는 한 스켈레톤으로 합친다. 정적 모델의 노드 애니메이션은 무시하고 정적 지오메트리로 가져온다.
- VRoid / VRM 1.0 캐릭터: `.vrm`을 `.glb`로 복사한 뒤 `blender --background --factory-startup --python Tools/VrmToGlb.py -- 모델.glb 모델_engine.glb`로 얼굴 모프를 12개(Blink, MouthOpen, MouthI/U/E/O, Joy, Angry, Sorrow, Fun, Surprised, BlinkLeft)로 줄여 내보낸 뒤 변환한다. MToon 셰이딩과 흔들림 뼈 설정은 넘어오지 않는다.
- 내장 PNG/JPEG. 알베도·노멀은 PNG로 변환하고, packed metallic/roughness는 G/B 채널을 각각 회색조 PNG로 분리한다.
- 부모/자식 변환, 회전, 비균일·음수 스케일, affine 행렬의 shear.
- glTF 오른손 좌표계에서 엔진 왼손 좌표계로 Z축을 반전하고 winding·노멀·접선도 변환한다. UV의 V축은 뒤집지 않는다.
- 한글 입력·출력 경로.
- 텍스처 변환(KHR_texture_transform: offset, rotation, scale)은 primitive UV에 구워 넣는다. 한 재질의 맵마다 변환이
  다르면 베이스 컬러의 변환을 모든 맵에 쓰고 경고를 출력한다.
- 크기가 0인 노드(애니메이션 장면에서 숨긴 물체)는 건너뛰고 경고를 출력한다. 모든 메시가 크기 0이면 오류다.

배치는 정점에 구워 넣는다. 따라서 `.E999` 오브젝트의 TRS는 항등값이며, 원래 계층과 피벗은 남지 않는다.
같은 GLB 메시를 여러 노드가 쓰더라도 현재 버전은 노드별 메시를 만든다. 재질과 변환한 텍스처는 공유한다.
저장된 접선은 현재 런타임 셰이더에서는 사용하지 않고 UV 미분으로 접선 공간을 계산한다.

## 실제 요철(디스플레이스먼트)

```powershell
E999Converter.exe Wall.glb Wall.E999 --displace 0.02 --subdivide 2
```

- `--displace <m>`: 불투명 재질의 높이 맵(노멀 맵에서 자동으로 만든 것, E999.md v8) 전체 범위가 이 거리(0..1 m)만큼 실제로 솟고 들어간다. 높이 0.5가 원래 표면이다.
- `--subdivide <0..4>`(기본 2): 그 재질을 쓰는 메시를 먼저 이만큼 나눈다(한 단계마다 삼각형 4배). 위치·UV·노멀·접선·색·스킨 가중치·모프는 중간값으로 채운다. 메시 하나가 정점 300만 개를 넘을 단계는 줄이고 경고한다.
- 같은 위치의 정점(UV 이음매)은 같이 움직여 틈이 생기지 않는다. 노멀과 노멀 맵은 그대로 두어 잔결은 노멀 맵이, 실루엣과 그림자는 실제 요철이 만든다. 그 재질의 시차 효과(heightScale)는 끈다.
- 구운 메시라 Raster·RT·그림자·물리 충돌 메시에 모두 똑같이 나타나고, 실행 중 비용은 늘어난 삼각형 수뿐이다. 거리에 따라 세분화가 바뀌는 테셀레이션은 아니다.
- 노멀 맵이 없거나 반복되지 않는(아틀라스) 재질은 높이 맵이 없어 그대로 둔다.
## 현재 제한

다음은 오류로 거부한다: Draco/Meshopt 압축 등 primitive 확장, sparse accessor, 외부 버퍼·외부/data URI 이미지,
PNG/JPEG가 아닌 이미지(KTX2/WebP), UV1 텍스처, 바인드 포즈가 서로 다른 스켈레톤 여러 개.

다음은 경고를 출력하고 무시한다: 투과(transmission)·volume·specular·iridescence·dispersion·unlit 확장
(금속/거칠기 기본 재질로 가져옴, 유리 재질은 Inspector에서 지정), 1.5가 아닌 IOR,
Blender 카메라·조명(에디터에서 다시 배치), 필터 설정(엔진의 anisotropic sampler 사용).
임의의 Blender 노드 그래프를 그대로 변환하지는 않는다. GLB에 표현된 지원 PBR 데이터만 변환한다.

입력 GLB 2047 MiB, 노드 65,536개와 계층 깊이 256 미만, primitive당 정점 4,000,000개, 출력 모델 2047 MiB와 메시 65,535개까지다.
Bistro(약 1 GB)·Sponza(약 0.6 GB, 2K 텍스처) 규모의 레벨을 변환할 수 있다.

## 빌드 및 검증

일반 프로젝트 빌드에 포함된다. 변환 도구만 빌드하려면 개발자 환경에서 실행한다.

```text
cmake --build --preset x64-Debug --target E999Converter
ctest --test-dir out/build/x64-Debug --output-on-failure
```

E999ConverterTests는 GLB 파일을 직접 생성해 계층·음수 스케일·노멀·winding·텍스처 채널,
잘못된 입력과 기존 출력 보존을 확인한다. 산출물은 `out/build/x64-Debug/tests/converter/run_*`에 둔다.
생성한 Cube.glb로 CLI 변환 후 ModelLoader 및 D3D12 렌더링 3프레임도 검증했다.
Blender에서 직접 내보낸 실제 작업 모델은 아직 제공되지 않아 해당 파일로는 검증하지 않았다.

참고: [glTF 2.0 규격](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html),
[cgltf 1.15](https://github.com/jkuhlmann/cgltf/tree/v1.15), [E999 포맷](E999.md).
