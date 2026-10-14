$ErrorActionPreference = 'Stop'
$taskRoot = Split-Path $PSScriptRoot -Parent
$taskDesigner = Join-Path $taskRoot 'out/deps/Qt/6.8.3/msvc2022_64/bin/designer.exe'
$taskUi = Join-Path $taskRoot 'Editor/qt/StudioWindow.ui'
if (!(Test-Path $taskDesigner)) { throw 'Run Tools/InstallQt.ps1 first, or open the UI file in your Qt Designer installation.' }
& $taskDesigner $taskUi
