$ErrorActionPreference = 'Stop'
# Pinned DirectXTex (MIT) for BC texture compression (A-3). Source only; built by CMake.
$root = Join-Path $PSScriptRoot '../out/deps/DirectXTex-may2026'
New-Item -ItemType Directory -Force -Path $root | Out-Null
$archive = Join-Path $root 'DirectXTex-may2026.zip'
if (!(Test-Path -LiteralPath $archive)) {
    Invoke-WebRequest 'https://codeload.github.com/microsoft/DirectXTex/zip/refs/tags/may2026' -OutFile $archive
}
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne '7BC5591F0FAEC970E71019775BB3AE1DD525E26895F022F39088C0EACF819436') {
    throw 'Pinned DirectXTex source archive hash mismatch.'
}
Expand-Archive -LiteralPath $archive -DestinationPath (Join-Path $root 'source') -Force
Write-Output 'Pinned DirectXTex may2026 source ready.'
