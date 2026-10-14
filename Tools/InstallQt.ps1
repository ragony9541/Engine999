param([string]$Python = '')
$ErrorActionPreference = 'Stop'
$taskRoot = Split-Path $PSScriptRoot -Parent
$taskSdk = Join-Path $taskRoot 'out/deps/Qt/6.8.3/msvc2022_64'
if ((Test-Path "$taskSdk/lib/cmake/Qt6/Qt6Config.cmake") -and (Test-Path "$taskSdk/bin/designer.exe")) { Write-Host "Qt is ready: $taskSdk"; exit 0 }
if (!$Python) {
    $taskBundled = Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'
    if (Test-Path $taskBundled) { $Python = $taskBundled } else { $Python = 'python' }
}
$taskAqt = Join-Path $taskRoot 'out/deps/aqt'
& $Python -m pip install --target $taskAqt 'aqtinstall==3.3.0'
if ($LASTEXITCODE -ne 0) { throw 'Cannot install the Qt download tool. Pass -Python with a Python 3 executable.' }
$taskOldPythonPath = $env:PYTHONPATH
try {
    $env:PYTHONPATH = $taskAqt
    & $Python -m aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 -O (Join-Path $taskRoot 'out/deps/Qt') --archives qtbase qttools
    if ($LASTEXITCODE -ne 0) { throw 'Qt SDK download failed.' }
} finally { $env:PYTHONPATH = $taskOldPythonPath }
Write-Host "Qt and Designer are ready: $taskSdk"
