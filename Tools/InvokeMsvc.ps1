$CompilerCommand = @($args)
$compilerArguments = New-Object 'System.Collections.Generic.List[string]'
for ($argumentIndex = 0; $argumentIndex -lt $CompilerCommand.Count; ++$argumentIndex) {
    $argument = $CompilerCommand[$argumentIndex]
    # Windows PowerShell -File splits -IC:\path at the colon as a named
    # parameter. Restore the compiler's compact drive-qualified include flag.
    if ($argument -match '^-I[A-Za-z]$' -and $argumentIndex + 1 -lt $CompilerCommand.Count -and $CompilerCommand[$argumentIndex + 1] -match '^[\\/]') {
        $argument += ':' + $CompilerCommand[++$argumentIndex]
    } elseif ($argument -in @('-external','-std','-arch','-diagnostics','-errorReport','-favor','-fp','-guard','-Zc','-volatile','-sourceDependencies') -and $argumentIndex + 1 -lt $CompilerCommand.Count) {
        $argument += ':' + $CompilerCommand[++$argumentIndex]
    }
    $compilerArguments.Add($argument)
}
$CompilerCommand = $compilerArguments.ToArray()
$ErrorActionPreference = 'Stop'
if (!$CompilerCommand -or $CompilerCommand.Count -eq 0) { throw 'Missing MSVC command.' }

# cl.exe may have only a localized resource DLL. Normalize /showIncludes output
# rather than assuming an English Visual Studio language pack is installed.
function Quote-WindowsArgument([string]$value) {
    '"' + [regex]::Replace([regex]::Replace($value, '(\\*)"', '$1$1\"'), '(\\+)$', '$1$1') + '"'
}
$startInfo = New-Object System.Diagnostics.ProcessStartInfo
$startInfo.FileName = $CompilerCommand[0]
$startInfo.Arguments = (($CompilerCommand | Select-Object -Skip 1 | ForEach-Object { Quote-WindowsArgument $_ }) -join ' ')
$startInfo.UseShellExecute = $false
$startInfo.CreateNoWindow = $true
$startInfo.RedirectStandardOutput = $true
$startInfo.RedirectStandardError = $true
$startInfo.StandardOutputEncoding = [System.Text.Encoding]::Default
$startInfo.StandardErrorEncoding = [System.Text.Encoding]::Default
$process = New-Object System.Diagnostics.Process
$process.StartInfo = $startInfo
[void]$process.Start()
$stdout = $process.StandardOutput.ReadToEndAsync()
$stderr = $process.StandardError.ReadToEndAsync()
$process.WaitForExit()
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
foreach ($line in ($stdout.Result -split '\r?\n')) {
    if ($line -match '^[^:]*:[^:]*:\s+((?:[A-Za-z]:[\\/]|\\\\|\.\.?[\\/]).*)$') {
        [Console]::WriteLine('Note: including file: ' + $Matches[1])
    } elseif ($line.Length -gt 0) {
        [Console]::WriteLine($line)
    }
}
[Console]::Error.Write($stderr.Result)
$compilerExit = $process.ExitCode
$process.Dispose()
exit $compilerExit
