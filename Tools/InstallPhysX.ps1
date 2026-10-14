param([string]$Python='')
$ErrorActionPreference='Stop'
$taskRoot=Split-Path $PSScriptRoot -Parent
$taskVersion=Get-Content (Join-Path $taskRoot 'cmake/PhysXVersion.json') -Raw | ConvertFrom-Json
$taskSdk=Join-Path $taskRoot ('out/deps/'+$taskVersion.archive_folder+'/physx')
if(Test-Path "$taskSdk/include/PxPhysicsAPI.h") { Write-Host "PhysX SDK is ready: $taskSdk";exit 0 }
if(!$Python){$taskBundled=Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe';if(Test-Path $taskBundled){$Python=$taskBundled}else{$Python='python'}}
$taskDeps=Join-Path $taskRoot 'out/deps'
New-Item -ItemType Directory -Force -Path $taskDeps | Out-Null
# Keep the archive's named directory: no system-wide SDK or driver install.
& $Python -c "import urllib.request,zipfile,io,pathlib; data=urllib.request.urlopen('https://github.com/NVIDIA-Omniverse/PhysX/archive/refs/tags/$($taskVersion.tag).zip',timeout=60).read(); zipfile.ZipFile(io.BytesIO(data)).extractall(pathlib.Path(r'$taskDeps'))"
if($LASTEXITCODE -ne 0){throw 'PhysX SDK download failed.'}
Write-Host "PhysX SDK is ready: $taskSdk"
