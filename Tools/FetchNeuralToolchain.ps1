$ErrorActionPreference = 'Stop'
# Versions required by the pinned RTXNS 1.5.0 SDK. These are local build/runtime
# dependencies; this script does not install drivers or change Windows settings.
$neuralPackages = @(
    @{ Root='Agility-1.721.3-preview'; File='Microsoft.Direct3D.D3D12.1.721.3-preview.zip'; Url='https://api.nuget.org/v3-flatcontainer/microsoft.direct3d.d3d12/1.721.3-preview/microsoft.direct3d.d3d12.1.721.3-preview.nupkg'; Hash='0131BCE1E4BACE3FC08C03018C29A09EDE2570B263721C6449B0EC75762AB22D' },
    @{ Root='Slang-2026.10'; File='slang-2026.10-windows-x86_64.zip'; Url='https://github.com/shader-slang/slang/releases/download/v2026.10/slang-2026.10-windows-x86_64.zip'; Hash='4D681FD6C40A028939D4907D714FB633A16895BD7AE8B8EF288401B805C17AA4' },
    @{ Root='DXC-1.10.2605.24'; File='dxc_preview_2026_05_22.zip'; Url='https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2605.24/dxc_preview_2026_05_22.zip'; Hash='045E2CFD900135F640954553038FEBBC98692599C5606376726D00541DAE69B6' }
)
foreach ($neuralPackage in $neuralPackages) {
    $neuralRoot = Join-Path $PSScriptRoot ('../out/deps/' + $neuralPackage.Root)
    New-Item -ItemType Directory -Force -Path $neuralRoot | Out-Null
    $neuralArchive = Join-Path $neuralRoot $neuralPackage.File
    if (!(Test-Path -LiteralPath $neuralArchive)) { Invoke-WebRequest $neuralPackage.Url -OutFile $neuralArchive }
    if ((Get-FileHash -LiteralPath $neuralArchive -Algorithm SHA256).Hash -ne $neuralPackage.Hash) {
        throw ('Pinned neural toolchain archive hash mismatch: ' + $neuralPackage.File)
    }
    Expand-Archive -LiteralPath $neuralArchive -DestinationPath (Join-Path $neuralRoot 'sdk') -Force
    Write-Output ($neuralPackage.Root + ' verified and ready.')
}
