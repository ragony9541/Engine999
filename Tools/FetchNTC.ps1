$ErrorActionPreference = 'Stop'
$ntcRoot = Join-Path $PSScriptRoot '../out/deps/RTXNTC-0.10.0'
New-Item -ItemType Directory -Force -Path $ntcRoot | Out-Null
$ntcArchive = Join-Path $ntcRoot 'RTXNTC_windows_x64_v0.10.0b.zip'
if (!(Test-Path -LiteralPath $ntcArchive)) {
    Invoke-WebRequest 'https://github.com/NVIDIA-RTX/RTXNTC/releases/download/v0.10.0-beta/RTXNTC_windows_x64_v0.10.0b.zip' -OutFile $ntcArchive
}
# Official GitHub release asset digest, not a hash of an unverified mirror.
if ((Get-FileHash -LiteralPath $ntcArchive -Algorithm SHA256).Hash -ne '2D349FAE349A14D0F35E856963F2C53D1CBBC4BB5FB1FE129EA6159C93D9E39D') {
    throw 'RTXNTC 0.10.0 archive hash mismatch.'
}
Expand-Archive -LiteralPath $ntcArchive -DestinationPath (Join-Path $ntcRoot 'sdk') -Force
$ntcLibraryArchive = Join-Path $ntcRoot 'RTXNTC-Library-35ec0395.zip'
if (!(Test-Path -LiteralPath $ntcLibraryArchive)) {
    Invoke-WebRequest 'https://codeload.github.com/NVIDIA-RTX/RTXNTC-Library/zip/35ec039503ef5e151c661beccc82390948dd5218' -OutFile $ntcLibraryArchive
}
# Library submodule commit pinned by the same RTXNTC release tag.
if ((Get-FileHash -LiteralPath $ntcLibraryArchive -Algorithm SHA256).Hash -ne '7311C5979D9BDE21282757F674C9E7897A65FBAAA95361D76C0A60A1DDB6BF4F') {
    throw 'RTXNTC library source archive hash mismatch.'
}
Expand-Archive -LiteralPath $ntcLibraryArchive -DestinationPath (Join-Path $ntcRoot 'source') -Force
Write-Output 'Pinned RTXNTC binaries ready for integration research; GPU renderer integration is not complete.'
