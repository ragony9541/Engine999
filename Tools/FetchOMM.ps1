$ErrorActionPreference = 'Stop'
$ommRoot = Join-Path $PSScriptRoot '../out/deps/OMM-1.9.2'
New-Item -ItemType Directory -Force -Path $ommRoot | Out-Null
$ommArchive = Join-Path $ommRoot 'Opacity.Micro-Map.SDK.Windows.zip'
if (!(Test-Path -LiteralPath $ommArchive)) {
    Invoke-WebRequest 'https://github.com/NVIDIA-RTX/OMM/releases/download/v1.9.2/Opacity.Micro-Map.SDK.Windows.zip' -OutFile $ommArchive
}
if ((Get-FileHash -LiteralPath $ommArchive -Algorithm SHA256).Hash -ne '101D91D97AD6CAD47776C998261F5B4FBA80FCA2DC2FF01A0DE56BDB6D574262') {
    throw 'OMM 1.9.2 SDK archive hash mismatch.'
}
Expand-Archive -LiteralPath $ommArchive -DestinationPath (Join-Path $ommRoot 'sdk') -Force
$ommLicense = Join-Path $ommRoot 'LICENSE.txt'
if (!(Test-Path -LiteralPath $ommLicense)) {
    Invoke-WebRequest 'https://raw.githubusercontent.com/NVIDIA-RTX/OMM/v1.9.2/LICENSE.txt' -OutFile $ommLicense
}
if ((Get-FileHash -LiteralPath $ommLicense -Algorithm SHA256).Hash -ne 'E57931049A9BFAB86291CA37DA884BD4C79D8D6A939D396AB101766AB2B3EA68') {
    throw 'OMM 1.9.2 licence hash mismatch.'
}
Write-Output 'Pinned OMM 1.9.2 runtime, headers, import library and licence ready.'
