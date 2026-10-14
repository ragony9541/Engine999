$ErrorActionPreference = "Stop"
$mgProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$mgSource = Join-Path $mgProjectRoot "out/deps/RTXMG-2.1.0"
if (!(Test-Path -LiteralPath $mgSource)) { & git clone --depth 1 --branch v2.1.0 https://github.com/NVIDIA-RTX/RTXMG.git $mgSource; if ($LASTEXITCODE -ne 0) { throw "RTXMG source download failed" } }
$mgTag = & git -C $mgSource describe --tags --exact-match
if ($LASTEXITCODE -ne 0 -or $mgTag -ne "v2.1.0") { throw "Existing RTXMG source must be v2.1.0; it was not changed." }
$mgNvapi = Join-Path $mgProjectRoot "out/deps/NVAPI-RTXMG"
$mgRevision = "87dca625e83fd89a983e19b904e5f3a580da90d2"
if (!(Test-Path -LiteralPath $mgNvapi)) {
 & git clone --no-checkout --depth 1 https://github.com/NVIDIA/nvapi.git $mgNvapi
 if ($LASTEXITCODE -ne 0) { throw "NVAPI download failed" }
 & git -C $mgNvapi fetch --depth 1 origin $mgRevision
 if ($LASTEXITCODE -ne 0) { throw "NVAPI pinned revision download failed" }
 & git -C $mgNvapi checkout --detach $mgRevision
 if ($LASTEXITCODE -ne 0) { throw "NVAPI pinned checkout failed" }
}
$mgCurrent = & git -C $mgNvapi rev-parse HEAD
if ($mgCurrent -ne $mgRevision) { throw "Existing NVAPI directory must match the RTXMG dependency revision; it was not changed." }
Write-Host "RTXMG v2.1.0 reference and pinned native cluster SDK ready. Large sample assets were not downloaded."
