param([ValidateSet("Release","Debug")][string]$Configuration="Release")
$ErrorActionPreference = "Stop"
$nrdProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$nrdSource = Join-Path $nrdProjectRoot "out/deps/NRD-4.17.3"
$nrdBuild = Join-Path $nrdProjectRoot $(if ($Configuration -eq "Debug") { "out/build/nrd-4.17.3-debug" } else { "out/build/nrd-4.17.3" })
$nrdRuntime = Join-Path $nrdSource $(if ($Configuration -eq "Debug") { "_Bin-Debug" } else { "_Bin" })
if (!(Test-Path -LiteralPath $nrdSource)) {
 & git clone --depth 1 --branch v4.17.3 https://github.com/NVIDIA-RTX/NRD.git $nrdSource
 if ($LASTEXITCODE -ne 0) { throw "NRD download failed" }
}
$nrdTag = & git -C $nrdSource describe --tags --exact-match
if ($LASTEXITCODE -ne 0 -or $nrdTag -ne "v4.17.3") { throw "Existing NRD directory must be at v4.17.3; it was not changed." }
$nrdVs = & "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$nrdVs) { throw "Visual Studio C++ tools are required" }
$nrdCmake = Join-Path $nrdVs "Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe"
$nrdDxc = Get-ChildItem "${env:ProgramFiles(x86)}/Windows Kits/10/bin/*/x64/dxc.exe" | Sort-Object FullName -Descending | Select-Object -First 1
if (!$nrdDxc) { throw "Windows SDK DXC is required" }
$nrdVcvars = Join-Path $nrdVs "VC/Auxiliary/Build/vcvars64.bat"
$nrdConfigure = 'call "{0}" >nul && "{1}" -S "{2}" -B "{3}" -G Ninja -DCMAKE_BUILD_TYPE={5} -DCMAKE_RUNTIME_OUTPUT_DIRECTORY="{6}" -DNRD_STATIC_LIBRARY=ON -DNRD_EMBEDS_DXIL_SHADERS=ON -DNRD_EMBEDS_DXBC_SHADERS=OFF -DNRD_EMBEDS_SPIRV_SHADERS=OFF -DNRD_NORMAL_ENCODING=4 -DSHADERMAKE_DXC_PATH="{4}"' -f $nrdVcvars,$nrdCmake,$nrdSource,$nrdBuild,$nrdDxc.FullName,$Configuration,$nrdRuntime
& cmd /d /c $nrdConfigure
if ($LASTEXITCODE -ne 0) { throw "NRD configure failed" }
$nrdCompile = 'call "{0}" >nul && "{1}" --build "{2}" --parallel 6' -f $nrdVcvars,$nrdCmake,$nrdBuild
& cmd /d /c $nrdCompile
if ($LASTEXITCODE -ne 0) { throw "NRD build failed" }
Write-Host "NRD v4.17.3 static DXIL $Configuration library ready. No NRD runtime DLL is required."
