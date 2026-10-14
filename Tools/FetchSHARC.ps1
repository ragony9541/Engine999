$ErrorActionPreference = 'Stop'
$sharcRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$sharcSource = Join-Path $sharcRoot 'out/deps/SHARC-4e21b585'
$sharcRevision = '4e21b585c33c83d723ca9a1e11bbb1090d145793'
if (!(Test-Path -LiteralPath $sharcSource)) {
    & git clone https://github.com/NVIDIA-RTX/SHARC.git $sharcSource
    if ($LASTEXITCODE -ne 0) { throw 'SHARC download failed' }
    & git -C $sharcSource checkout --detach $sharcRevision
    if ($LASTEXITCODE -ne 0) { throw 'SHARC checkout failed' }
}
$sharcActual = & git -C $sharcSource rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $sharcActual -ne $sharcRevision) {
    throw 'Existing SHARC directory is at a different revision; it was not changed.'
}
Write-Host 'Pinned SHaRC 1.8.3 shader headers ready. No runtime DLL is required.'
