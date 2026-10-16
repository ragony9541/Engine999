$ErrorActionPreference = 'Stop'
# Pinned source archives for the game-system libraries (downloaded 2026-10-17):
# Recast/Detour navmesh, tinyexr (EXR images), stb_vorbis (OGG audio), MikkTSpace (tangents).
# Each goes to out/deps/<name>/ and is only extracted; nothing inside is executed.
$deps = Join-Path $PSScriptRoot '../out/deps'
$libraries = @(
    @{ Folder = 'recastnavigation-1.6.0'; File = 'recastnavigation-v1.6.0.zip'; Url = 'https://codeload.github.com/recastnavigation/recastnavigation/zip/refs/tags/v1.6.0'; Sha256 = '8B50C62177249554B226514B307E6C529934A62B3926822777BF6ABB8906A155' },
    @{ Folder = 'tinyexr-3.2.0'; File = 'tinyexr-v3.2.0.zip'; Url = 'https://codeload.github.com/syoyo/tinyexr/zip/refs/tags/v3.2.0'; Sha256 = '12A458E2E92A7072E26927BA4E53276CE35605EFB2E0418E7C5210CBC81DE2DF' },
    @{ Folder = 'stb-2c980bb5'; File = 'stb-2c980bb59875b0d32144a71867fbdebb2f77cd20.zip'; Url = 'https://codeload.github.com/nothings/stb/zip/2c980bb59875b0d32144a71867fbdebb2f77cd20'; Sha256 = '8E59F72B0780690CDA64726804269F638A3BE77B9D1506EA95F443F7964BCCF0' },
    @{ Folder = 'MikkTSpace-3e895b49'; File = 'MikkTSpace-3e895b49d05ea07e4c2133156cfa94369e19e409.zip'; Url = 'https://codeload.github.com/mmikk/MikkTSpace/zip/3e895b49d05ea07e4c2133156cfa94369e19e409'; Sha256 = '0FD3D51F10DD521CFB72195C6FC8112FE935A48F7ED86C511F3B2B9FFEBEA45D' }
)
foreach ($library in $libraries) {
    $root = Join-Path $deps $library.Folder
    New-Item -ItemType Directory -Force -Path $root | Out-Null
    $archive = Join-Path $root $library.File
    if (!(Test-Path -LiteralPath $archive)) { Invoke-WebRequest $library.Url -OutFile $archive -UseBasicParsing }
    if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $library.Sha256) { throw "Pinned archive hash mismatch: $($library.File)" }
    Expand-Archive -LiteralPath $archive -DestinationPath (Join-Path $root 'source') -Force
}
Write-Output 'Pinned Recast/Detour 1.6.0, tinyexr 3.2.0, stb (stb_vorbis) and MikkTSpace sources ready.'
