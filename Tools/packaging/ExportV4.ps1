# Package an already built V4 distribution. No files are written with -WhatIf.
[CmdletBinding(SupportsShouldProcess)]
param([string]$Bin = (Join-Path $PSScriptRoot '..\..\out\build\x64-Release-dist\bin'))
$ErrorActionPreference = 'Stop'
$root = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'Engine999_Build\Engine999_V4'
$header = Get-Content -LiteralPath (Join-Path $PSScriptRoot '..\..\Engine\core\BuildVersion.h') -Raw
if ($header -notmatch 'BuildVersion\s*=\s*"(\d+\.\d+\.\d+(?:\.\d+)?)"') { throw 'Missing Engine999 version.' }
$version = $Matches[1]
$name = "Engine999SetupV$version"
$exe = Join-Path $root "$name.exe"
$checksum = Join-Path $root "$name.sha256.txt"
if (-not $PSCmdlet.ShouldProcess($root, "Export $name.exe and SHA256")) { return }
if ([version]$version -le [version]'1.4.0.2') { throw 'Increment the version beyond the last V3 release before packaging V4.' }
if ((Test-Path -LiteralPath $exe) -or (Test-Path -LiteralPath $checksum)) { throw "Release already exists: $name" }
$exporter = Join-Path $Bin 'GameExporter.exe'
$editor = Get-Item -LiteralPath (Join-Path $Bin 'Editor.exe')
$expected = if ($version.Split('.').Length -eq 3) { "$version.0" } else { $version }
if ($editor.VersionInfo.FileVersionRaw -ne [version]$expected) { throw "Editor.exe must be rebuilt for $expected." }
[IO.Directory]::CreateDirectory($root) | Out-Null
$stage = Join-Path $root ([guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($stage) | Out-Null
$setup = Join-Path $stage "$name.exe"
& $exporter --editor-setup $setup $Bin
if ($LASTEXITCODE -ne 0) { throw "Export failed. Inspect $stage" }
$hash = (Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash.ToLowerInvariant()
$sum = Join-Path $stage "$name.sha256.txt"
[IO.File]::WriteAllText($sum, "$hash  $name.exe" + [Environment]::NewLine, [Text.Encoding]::ASCII)
[IO.File]::Move($setup,$exe)
[IO.File]::Move($sum,$checksum)
[IO.Directory]::Delete($stage)
Get-Item -LiteralPath $exe,$checksum
