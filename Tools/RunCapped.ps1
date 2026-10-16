# Runs a command inside a Job Object with a per-process commit limit (killed when exceeded) and
# logs private commit every $Every seconds. Usage: Capped.ps1 -Exe x -Args "a b" -Log file -LimitGB 24
param([string]$Exe,[string]$Arguments="",[string]$Log,[double]$LimitGB=24,[int]$Every=15,[string]$WorkDir=".")
Add-Type -TypeDefinition @"
using System;using System.Runtime.InteropServices;
public static class CapJob{
 [StructLayout(LayoutKind.Sequential)] public struct BASIC{public long a,b;public uint LimitFlags;public UIntPtr c,d;public uint e;public UIntPtr f;public uint g,h;}
 [StructLayout(LayoutKind.Sequential)] public struct IO{public ulong a,b,c,d,e,f;}
 [StructLayout(LayoutKind.Sequential)] public struct EXT{public BASIC Basic;public IO Io;public UIntPtr ProcessMemoryLimit,JobMemoryLimit,PeakProcess,PeakJob;}
 [DllImport("kernel32.dll",SetLastError=true)] public static extern IntPtr CreateJobObject(IntPtr a,string n);
 [DllImport("kernel32.dll",SetLastError=true)] public static extern bool SetInformationJobObject(IntPtr j,int c,ref EXT i,int l);
 [DllImport("kernel32.dll",SetLastError=true)] public static extern bool AssignProcessToJobObject(IntPtr j,IntPtr p);
 public static IntPtr Make(ulong bytes){var j=CreateJobObject(IntPtr.Zero,null);var e=new EXT();e.Basic.LimitFlags=0x100|0x2000;e.ProcessMemoryLimit=new UIntPtr(bytes);if(!SetInformationJobObject(j,9,ref e,Marshal.SizeOf(typeof(EXT))))throw new Exception("SetInformationJobObject "+Marshal.GetLastWin32Error());return j;}
}
"@
$job=[CapJob]::Make([uint64]($LimitGB*1GB))
$outFile="$Log.out"; $psi=New-Object Diagnostics.ProcessStartInfo "cmd.exe","/c `"`"$Exe`" $Arguments > `"$outFile`" 2>&1`""; $psi.UseShellExecute=$false; $psi.CreateNoWindow=$true; $psi.WorkingDirectory=(Resolve-Path $WorkDir).Path
# The shell starts suspended-in-practice (cmd needs a moment before launching the child), and children inherit the job.
$p=[Diagnostics.Process]::Start($psi); if(-not [CapJob]::AssignProcessToJobObject($job,$p.Handle)){ $p.Kill(); throw "assign failed" }
$name=[IO.Path]::GetFileNameWithoutExtension($Exe); $t0=Get-Date
"start $(Get-Date -Format T) limit ${LimitGB}GB pid $($p.Id)" | Out-File $Log -Encoding utf8
while(-not $p.WaitForExit($Every*1000)){ $c=Get-CimInstance Win32_Process -Filter "ParentProcessId=$($p.Id)" | Where-Object Name -like "$name*"; $mb=if($c){[int]($c.PrivatePageCount/1MB)}else{0}; $last=(Get-Content $outFile -Tail 1 -ErrorAction SilentlyContinue); "{0,6:N0}s commit {1,8:N0} MB | {2}" -f ((Get-Date)-$t0).TotalSeconds,$mb,$last | Out-File $Log -Append -Encoding utf8 }
"exit $($p.ExitCode) after $([int]((Get-Date)-$t0).TotalSeconds)s" | Out-File $Log -Append -Encoding utf8
exit $p.ExitCode
