$ErrorActionPreference = 'Stop'
$workspace = Split-Path $PSScriptRoot -Parent
$destination = Join-Path $workspace 'out/deps/CUDA-13.2'
$downloads = Join-Path $workspace 'out/deps/cuda-downloads'
New-Item -ItemType Directory -Force -Path $destination,$downloads | Out-Null
$base = 'https://developer.download.nvidia.com/compute/cuda/redist/'
$manifest = Invoke-RestMethod ($base + 'redistrib_13.2.0.json')
$manifest | ConvertTo-Json -Depth 10 | Set-Content (Join-Path $downloads 'redistrib_13.2.0.json') -Encoding utf8
foreach ($component in @('cuda_nvcc','cuda_cudart','cuda_cccl','cuda_crt','libnvvm')) {
    $package = $manifest.$component.'windows-x86_64'
    if (!$package) { throw "NVIDIA Windows component missing: $component" }
    $archive = Join-Path $downloads ($component + '.zip')
    if (!(Test-Path -LiteralPath $archive) -or (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant() -ne $package.sha256) {
        Invoke-WebRequest ($base + $package.relative_path) -OutFile $archive
    }
    if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant() -ne $package.sha256) { throw "CUDA checksum mismatch: $component" }
    $unpacked = Join-Path $downloads $component
    Expand-Archive -LiteralPath $archive -DestinationPath $unpacked -Force
    $root = Get-ChildItem -LiteralPath $unpacked -Directory | Select-Object -First 1
    foreach ($entry in Get-ChildItem -LiteralPath $root.FullName) {
        if ($entry.Name -eq 'LICENSE.txt') { Copy-Item -LiteralPath $entry.FullName -Destination (Join-Path $destination ($component + '-LICENSE.txt')) -Force }
        else { Copy-Item -LiteralPath $entry.FullName -Destination $destination -Recurse -Force }
    }
}
Write-Host "CUDA build tools ready: $destination"
