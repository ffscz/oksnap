# Test: zapamatované rozložení, režim zachycení, otevření z ikony v oznamovací oblasti.
param([string]$Exe = "$PSScriptRoot\..\build\novy\OKSnap.exe")
$ErrorActionPreference = 'Stop'
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class W {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, string t);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
}
'@
$ini = Join-Path (Split-Path $Exe) 'oksnap.ini'
$bak = "$ini.bak-test"
Copy-Item $ini $bak -Force
function Get-Main { for ($i = 0; $i -lt 50; $i++) { $h = [W]::FindWindowW('OKSnapMain', [NullString]::Value); if ($h -ne [IntPtr]::Zero) { return $h }; Start-Sleep -Milliseconds 100 }; throw 'okno nenalezeno' }
function Get-Rect($h) { $r = New-Object W+RECT; [void][W]::GetWindowRect($h, [ref]$r); "$($r.L),$($r.T),$($r.R),$($r.B)" }
function Get-Ini($key) { (Get-Content $ini -Encoding Unicode | Where-Object { $_ -like "$key=*" } | Select-Object -First 1) }
try {
    $p = Start-Process $Exe -PassThru
    $h = Get-Main
    Start-Sleep -Milliseconds 600
    "1) start: viditelne=$([W]::IsWindowVisible($h)) rect=$(Get-Rect $h)"
    [void][W]::SendMessageW($h, 0x0111, [IntPtr](120 + 2), [IntPtr]::Zero)   # režim Okno
    [void][W]::SetWindowPos($h, [IntPtr]::Zero, 150, 120, 1100, 720, 0x14)
    [void][W]::SendMessageW($h, 0x0232, [IntPtr]::Zero, [IntPtr]::Zero)      # WM_EXITSIZEMOVE
    "2) po presunu: rect=$(Get-Rect $h) $(Get-Ini 'RailMode')"
    [void][W]::SendMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)      # WM_CLOSE = schovat do lišty
    Start-Sleep -Milliseconds 300
    "3) po zavreni krizkem: viditelne=$([W]::IsWindowVisible($h)) bezi=$(-not $p.HasExited)"
    [void][W]::SendMessageW($h, 0x8001, [IntPtr]::Zero, [IntPtr](0x400))     # WM_APP_TRAY, NIN_SELECT
    Start-Sleep -Milliseconds 300
    "4) klik na ikonu: viditelne=$([W]::IsWindowVisible($h))"
    [void][W]::SendMessageW($h, 0x8001, [IntPtr]::Zero, [IntPtr](0x400))
    Start-Sleep -Milliseconds 300
    "5) druhy klik: viditelne=$([W]::IsWindowVisible($h)) (ma zustat otevrene)"
    [void][W]::PostMessageW($h, 0x0111, [IntPtr]203, [IntPtr]::Zero)          # Ukončit
    $p.WaitForExit(5000) | Out-Null
    "6) ukonceno=$($p.HasExited) ini: $(Get-Ini 'Left') $(Get-Ini 'Top') $(Get-Ini 'Right') $(Get-Ini 'Bottom') $(Get-Ini 'RailMode')"
    $p = Start-Process $Exe -PassThru
    $h = Get-Main
    Start-Sleep -Milliseconds 600
    "7) znovu spusteno: viditelne=$([W]::IsWindowVisible($h)) rect=$(Get-Rect $h) $(Get-Ini 'RailMode')"
    [void][W]::PostMessageW($h, 0x0111, [IntPtr]203, [IntPtr]::Zero)
    $p.WaitForExit(5000) | Out-Null
} finally {
    Get-Process OKSnap -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq (Resolve-Path $Exe).Path } | Stop-Process -Force
    Copy-Item $bak $ini -Force
    Remove-Item $bak
}
