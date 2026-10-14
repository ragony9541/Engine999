$ErrorActionPreference = 'Stop'
# Version used by the pinned RTXMG 2.1.0 cluster LOD baker.
$meshoptRoot = Join-Path $PSScriptRoot '../out/deps/meshoptimizer-1.1'
New-Item -ItemType Directory -Force -Path $meshoptRoot | Out-Null
$meshoptArchive = Join-Path $meshoptRoot 'meshoptimizer-v1.1.zip'
if (!(Test-Path -LiteralPath $meshoptArchive)) {
    Invoke-WebRequest 'https://codeload.github.com/zeux/meshoptimizer/zip/refs/tags/v1.1' -OutFile $meshoptArchive
}
if ((Get-FileHash -LiteralPath $meshoptArchive -Algorithm SHA256).Hash -ne '6AECC2D3B4328F1F5F4127FB16A144DE80CC9EB35C32387807C8C04B0B6DBBF3') {
    throw 'Pinned meshoptimizer source archive hash mismatch.'
}
Expand-Archive -LiteralPath $meshoptArchive -DestinationPath (Join-Path $meshoptRoot 'source') -Force
Write-Output 'Pinned meshoptimizer 1.1 source ready; hierarchy GPU integration is not complete.'
