$ErrorActionPreference = 'Stop'
$rtxnsRoot = Join-Path $PSScriptRoot '../out/deps/RTXNS-1.5.0'
New-Item -ItemType Directory -Force -Path $rtxnsRoot | Out-Null
$rtxnsArchive = Join-Path $rtxnsRoot 'RTXNS-f309ae68.zip'
if (!(Test-Path -LiteralPath $rtxnsArchive)) {
    Invoke-WebRequest 'https://codeload.github.com/NVIDIA-RTX/RTXNS/zip/f309ae68677a67060cc6ded2d0af925a3931435f' -OutFile $rtxnsArchive
}
# Official v1.5.0 tag points to this exact source commit. No OS settings are changed.
if ((Get-FileHash -LiteralPath $rtxnsArchive -Algorithm SHA256).Hash -ne 'E47B64746D3A6E613C15748ACDA8DF0C5056F34A0378CFD2952465C19CB71B0C') {
    throw 'Pinned RTXNS source archive hash mismatch.'
}
Expand-Archive -LiteralPath $rtxnsArchive -DestinationPath (Join-Path $rtxnsRoot 'source') -Force
Write-Output 'Pinned RTXNS 1.5.0 source ready. This is not completed GPU engine integration.'