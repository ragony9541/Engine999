$ErrorActionPreference = "Stop"
$rtxdiProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$rtxdiDestination = Join-Path $rtxdiProjectRoot "out/deps/RTXDI-3.1.0"
if (!(Test-Path -LiteralPath $rtxdiDestination)) {
    & git clone --depth 1 --branch v3.1.0 https://github.com/NVIDIA-RTX/RTXDI.git $rtxdiDestination
    if ($LASTEXITCODE -ne 0) { throw "RTXDI download failed" }
}
$rtxdiTag = & git -C $rtxdiDestination describe --tags --exact-match
if ($LASTEXITCODE -ne 0 -or $rtxdiTag -ne "v3.1.0") { throw "Existing RTXDI directory must be at v3.1.0; it was not changed." }
& git -C $rtxdiDestination submodule update --init --depth 1 Libraries/Rtxdi
if ($LASTEXITCODE -ne 0) { throw "RTXDI runtime submodule download failed" }
$rtxdiCommit = & git -C (Join-Path $rtxdiDestination "Libraries/Rtxdi") rev-parse HEAD
if ($rtxdiCommit -ne "f12037fa8e97ebc08e9e3edfd2de528ed1772a4b") { throw "Unexpected RTXDI runtime revision" }
Write-Host "RTXDI 3.1.0 runtime ready. Samples/Donut/scene assets were not downloaded."
