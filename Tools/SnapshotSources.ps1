# Source snapshot without version control: zips the hand-written project sources
# into out/backups/<timestamp>-<label>.zip. Never overwrites an existing snapshot.
param([Parameter(Mandatory = $true)][string]$Label)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$safe = ($Label -replace '[^A-Za-z0-9_.-]', '-')
$folder = Join-Path $root 'out/backups'
New-Item -ItemType Directory -Force $folder | Out-Null
$target = Join-Path $folder ("{0}-{1}.zip" -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $safe)
if (Test-Path $target) { throw "Snapshot already exists: $target" }
$items = @('Engine', 'Editor', 'Shaders', 'Tools', 'Tests', 'Docs', 'Assets/Studio', 'Assets/Editor', 'cmake',
    'CMakeLists.txt', 'CMakePresets.json', 'AGENTS.md', 'TODO.md') |
    ForEach-Object { Join-Path $root $_ } | Where-Object { Test-Path $_ }
Compress-Archive -LiteralPath $items -DestinationPath $target -CompressionLevel Optimal
$size = [math]::Round((Get-Item $target).Length / 1MB, 1)
Write-Output "Snapshot $target ($size MB)"
