# GPU compatibility run for another graphics card (GTX 10 / RTX 20 / 30 / 50, AMD, Intel).
# Install the card as the high-performance GPU, then from the repository root:
#   powershell -ExecutionPolicy Bypass -File Tools\GpuCompatibility.ps1
# 1. GpuCompatibilityReport records what the GPU/driver supports (caps.json).
# 2. Only the CTest groups that apply to those capabilities run (16 GB cap, E999_BACKGROUND=1).
#    Groups that do not apply are listed as "not supported by this GPU", not as failures.
# 3. Results go to out/build/gpu-compat/<GPU>-<time>/ (summary.md, caps.json, tests.xml, ctest.log).
param([string]$Build="out/build/x64-Release",[double]$LimitGB=16,[switch]$CoreOnly)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent;Set-Location $root
$bin=Join-Path $Build 'bin';$report=Join-Path $bin 'GpuCompatibilityReport.exe'
if(-not(Test-Path $report)){throw "Build the Release tree first ($report missing)."}
$ctest=Get-ChildItem "C:\Program Files\Microsoft Visual Studio\*\*\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe" -ErrorAction SilentlyContinue|Select-Object -First 1 -ExpandProperty FullName
if(-not $ctest){$ctest=(Get-Command ctest -ErrorAction Stop).Source}
$env:E999_BACKGROUND='1'
$stamp=Get-Date -Format 'yyyyMMdd-HHmm';$work=Join-Path $root "out/build/gpu-compat/probe-$stamp";New-Item -ItemType Directory -Force $work|Out-Null

# 1. Capabilities.
& powershell -NoProfile -File (Join-Path $PSScriptRoot 'RunCapped.ps1') -Exe (Resolve-Path $report).Path -Arguments "`"$work\caps.json`"" -WorkDir (Resolve-Path $bin).Path -Log "$work\caps.log" -LimitGB $LimitGB
if(-not(Test-Path "$work\caps.json")){throw "Capability report failed; see $work\caps.log and $work\caps.log.out"}
$caps=Get-Content "$work\caps.json" -Raw|ConvertFrom-Json
$name=($caps.gpu -replace '[^A-Za-z0-9]+','-').Trim('-');$out=Join-Path $root "out/build/gpu-compat/$name-$stamp";Rename-Item $work $out
$nvidia=$caps.vendor -eq 'NVIDIA';$rt=$caps.dxr11 -and $caps.rtRenderer

# 2. Test groups: name, applies, reason when not, tests.
$groups=@(
 @{n='Core (Raster, editor, CPU physics, game package)';ok=$true;why='';t='RenderLifecycleTests','TemporalStabilityProbe','RasterFeatureProbe','DisplayScalerTests','StudioEmbeddedSmoke','CpuPhysicsFallbackTests','CpuGameServicesTests','CpuSkeletonPhysicsTests','NavRuntimeTests','GameUiTests','StudioWorkflowSmoke','StudioGizmoSmoke','StudioLightCameraSmoke','StudioProductionSmoke','StudioProductionToolsSmoke','StudioGameplaySmoke','StudioGameSystemsSmoke','StudioSkeletalSmoke','StudioCharacterLabSmoke','StudioAdvancedGameplaySmoke','GameplayRuntimeTests','GamePackageTests'},
 @{n='NVIDIA Flow (smoke and fire)';ok=[bool]$caps.flowDevice;why="Flow: $($caps.flowReason)$($caps.flowDeviceReason)";t='FlowD3D12Tests'},
 @{n='PhysX GPU';ok=[bool]$caps.physicsGpu;why='no CUDA-capable PhysX GPU (games use CPU physics)';t='PhysicsTests','StudioGpuPhysicsSmoke','ParticleTests','GameServicesTests','SkeletonTests'},
 @{n='Standalone RT';ok=$rt;why="DXR $($caps.dxrTier), SM $($caps.shaderModel): $($caps.rtReason) (games use Raster)";t='StandaloneRtProbe','RasterRtSeparationProbe','RtHistoryTests','RtMaterialTests','RtManyLightsTests','RtMaterialMapsTests','RtHdrTests','RtDecalTests','RtAtmosphereTests','RtPostTests','RtManyObjectsTests','RtMotionTests','RtMaterialLobesTests','TerrainTests','TextureStreamingTests','TextureCookingTests','TangentGpuTests','MaterialGraphSceneTests','RasterMaterialMapsTests','CtfMaterialTests','EyeModelTests','FluidSceneTests','FluidRuntimeTests','StudioRtPreviewSmoke'},
 @{n='RT 16-bit paths (ReSTIR PT, SHaRC)';ok=$rt -and $caps.native16Bit;why='needs RT and native 16-bit shader operations';t='PtMotionTests','PtMotionDeformTests','PtMotionKeyTests','SharcTests'},
 @{n='DLSS (SR / RR / FG)';ok=$rt -and $caps.dlssSuperResolution;why="DLSS: $($caps.dlssMessage)";t='StudioRtDlssSmoke'},
 @{n='SER (NVAPI)';ok=$rt -and $caps.ser;why='NVAPI SER unavailable';t='SerTests'},
 @{n='Opacity Micromaps';ok=$rt -and $caps.omm;why='NVAPI OMM unavailable';t='OmmTests','OmmBackendTests'},
 @{n='NRC (NVIDIA, CUDA)';ok=$rt -and $nvidia;why='NRC is NVIDIA-only';t='NrcTests','StudioNrcPreviewSmoke'},
 @{n='Mega Geometry clusters';ok=$rt -and $caps.megaGeometry;why='NVAPI cluster operations unavailable';t='RtClusterLodTests','ClusterLodGpuTests'},
 @{n='NTC textures';ok=$rt;why='needs RT';t='NtcTextureGpuTests','NtcBindlessGpuTests','NtcMaterialGpuTests'},
 @{n='Neural Shading (preview runtime)';ok=$rt -and $caps.neuralPreview;why="Neural: $($caps.neuralReason)";t='RtNeuralShadingTests'}
)
if($CoreOnly){foreach($g in $groups[1..($groups.Count-1)]){$g.ok=$false;$g.why='skipped (-CoreOnly)'}}
$selected=@();foreach($g in $groups){if($g.ok){$selected+=$g.t}}
$selected|Set-Content "$out\tests.txt" -Encoding ascii

# 3. Run the applicable tests.
& powershell -NoProfile -File (Join-Path $PSScriptRoot 'RunCapped.ps1') -Exe $ctest -Arguments "--tests-from-file `"$out\tests.txt`" --output-on-failure --output-junit `"$out\tests.xml`"" -WorkDir (Resolve-Path $Build).Path -Log "$out\ctest.log" -LimitGB $LimitGB
$results=@{};if(Test-Path "$out\tests.xml"){foreach($c in ([xml](Get-Content "$out\tests.xml" -Raw)).testsuite.testcase){$state=if($c.failure){'FAIL'}elseif($c.skipped -or $c.status -eq 'notrun' -or $c.status -eq 'disabled'){'skip'}else{'pass'};$results[$c.name]=@{s=$state;t=[double]$c.time}}}

# Summary.
$lines=@("# GPU compatibility: $($caps.gpu)","","- Driver $($caps.driver), $($caps.videoMemoryMiB) MiB, feature level $($caps.featureLevel), SM $($caps.shaderModel), DXR $($caps.dxrTier), wave $($caps.waveLanesMin)..$($caps.waveLanesMax), native 16-bit $($caps.native16Bit)","- DLSS: $($caps.dlssMessage)","- PhysX: $(if($caps.physicsGpu){'GPU'}else{'CPU'}) (runs: $($caps.physicsRuns) $($caps.physicsReason))","- Flow: $($caps.flowDevice) $($caps.flowReason)$($caps.flowDeviceReason)","- RT renderer: $($caps.rtRenderer) $($caps.rtReason)","- SER $($caps.ser), OMM $($caps.omm), LSS $($caps.lss), Mega Geometry $($caps.megaGeometry), Neural preview $($caps.neuralPreview)","")
$fail=0;$pass=0
foreach($g in $groups){
 if(-not $g.ok){$lines+=$(if($CoreOnly -and $g.n -notlike 'Core*'){"## $($g.n): not run"}else{"## $($g.n): not supported by this GPU"});$lines+="- $($g.why)";$lines+="";continue}
 $lines+="## $($g.n)"
 foreach($t in $g.t){$r=$results[$t];if(-not $r){$lines+="- $t : not run";continue};if($r.s -eq 'FAIL'){$fail++}elseif($r.s -eq 'pass'){$pass++};$lines+=("- {0} : {1} ({2:N0} s)" -f $t,$r.s,$r.t)}
 $lines+=""
}
$lines+="Passed $pass, failed $fail. Logs: ctest.log.out (test output), tests.xml."
$lines|Set-Content "$out\summary.md" -Encoding utf8
$lines|ForEach-Object{Write-Host $_}
Write-Host "`nReport folder: $out"
