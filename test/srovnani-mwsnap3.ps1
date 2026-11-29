# Srovnání nároků MWSnap 3 a OKSnap: start, paměť, vlákna, handly, GDI/USER objekty, CPU v klidu.
param([int]$Runs = 3)
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class Gr {
    [DllImport("user32.dll")] public static extern uint GetGuiResources(IntPtr h, uint flags);
}
'@
$apps = @(
    @{ Name = 'MWSnap 3'; Exe = 'C:\Program Files (x86)\MWSnap\MWSnap.exe'; Args = @(); Proc = 'MWSnap' },
    @{ Name = 'OKSnap'; Exe = (Join-Path (Split-Path $PSScriptRoot) 'build\test\OKSnap.exe'); Args = @('--instance', 'Mereni'); Proc = 'OKSnap' }
)
foreach ($a in $apps) {
    if (Get-Process $a.Proc -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $a.Exe }) { "$($a.Name) uz bezi, preskakuji"; continue }
    $rows = @()
    for ($r = 0; $r -lt $Runs; $r++) {
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $p = if ($a.Args.Count) { Start-Process $a.Exe -ArgumentList $a.Args -PassThru } else { Start-Process $a.Exe -PassThru }
        while ($sw.ElapsedMilliseconds -lt 15000) {
            $p.Refresh()
            if ($p.MainWindowHandle -ne [IntPtr]::Zero) { break }
            Start-Sleep -Milliseconds 10
        }
        $start = $sw.ElapsedMilliseconds
        Start-Sleep 3
        $p.Refresh()
        $cpu0 = $p.TotalProcessorTime.TotalMilliseconds
        Start-Sleep 10
        $p.Refresh()
        $cpu = $p.TotalProcessorTime.TotalMilliseconds - $cpu0
        $rows += [pscustomobject]@{
            Start_ms = $start
            WorkingSet_MB = [math]::Round($p.WorkingSet64 / 1MB, 1)
            Private_MB = [math]::Round($p.PrivateMemorySize64 / 1MB, 1)
            Vlakna = $p.Threads.Count
            Handly = $p.HandleCount
            GDI = [Gr]::GetGuiResources($p.Handle, 0)
            USER = [Gr]::GetGuiResources($p.Handle, 1)
            CPU_10s_ms = [math]::Round($cpu, 1)
        }
        $p.CloseMainWindow() | Out-Null
        if (-not $p.WaitForExit(3000)) { $p.Kill() }
        Start-Sleep 1
    }
    "== $($a.Name) ($([math]::Round((Get-Item $a.Exe).Length / 1KB)) KB, $((Get-Item $a.Exe).VersionInfo.FileVersion))"
    $rows | Format-Table -AutoSize | Out-String
}
