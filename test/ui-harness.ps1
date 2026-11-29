# Pomůcky pro ruční procházení UI: najít okna aplikace, vyfotit je (PrintWindow), poslat příkaz nebo klik.
# Použití: . .\ui-harness.ps1; Start-App; Send-Cmd 142; Save-Win (Find-Win 'OKSnapTool') kapatko
$ErrorActionPreference = 'Stop'
if (-not ('UiH' -as [type])) {
Add-Type -ReferencedAssemblies System.Drawing.Common, System.Drawing.Primitives, System.Collections, System.Runtime, System.Runtime.InteropServices, System.Linq, System.Private.CoreLib, System.Private.Windows.GdiPlus, System.Private.Windows.Core, System.ComponentModel.Primitives @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Text;
public static class UiH {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, string t);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc p, IntPtr l);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr parent, EnumProc p, IntPtr l);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    delegate bool EnumProc(IntPtr h, IntPtr l);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    public static string Cls(IntPtr h) { var s = new StringBuilder(256); GetClassNameW(h, s, 256); return s.ToString(); }
    public static string Txt(IntPtr h) { var s = new StringBuilder(512); GetWindowTextW(h, s, 512); return s.ToString(); }
    public static List<IntPtr> Windows(uint pid) {
        var o = new List<IntPtr>();
        EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); if (p == pid) o.Add(h); return true; }, IntPtr.Zero);
        return o;
    }
    public static List<IntPtr> Children(IntPtr parent) {
        var o = new List<IntPtr>();
        EnumChildWindows(parent, (h, l) => { o.Add(h); return true; }, IntPtr.Zero);
        return o;
    }
    public static string Shot(IntPtr h, string path) {
        RECT r; GetWindowRect(h, out r);
        int w = r.R - r.L, hh = r.B - r.T;
        if (w <= 0 || hh <= 0) return "prazdne okno";
        using (var b = new Bitmap(w, hh, PixelFormat.Format32bppArgb)) {
            using (var g = Graphics.FromImage(b)) {
                IntPtr dc = g.GetHdc();
                PrintWindow(h, dc, 2);
                g.ReleaseHdc(dc);
            }
            b.Save(path, ImageFormat.Png);
        }
        return w + "x" + hh;
    }
    public static IntPtr Lp(int x, int y) { return (IntPtr)((y << 16) | (x & 0xFFFF)); }
}
'@
}
$Global:TestDir = (Join-Path (Split-Path $PSScriptRoot) 'build\test')
$Global:ShotDir = (Join-Path (Split-Path $PSScriptRoot) 'test\ui\walk')
New-Item -ItemType Directory -Force $Global:ShotDir | Out-Null

function Get-AppProc { Get-Process OKSnap -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$Global:TestDir\*" } | Select-Object -First 1 }
function Start-App {
    if (Get-AppProc) { return }
    $env:OKSNAP_TEXTCHECK = Join-Path $Global:ShotDir 'text-check.log'   # aplikace sem zapíše useknuté texty
    $env:OKSNAP_I18NCHECK = Join-Path $Global:ShotDir 'i18n-chybi.log'   # texty bez anglického překladu
    $a = @('--instance', 'Test')
    if ($Global:AppLang) { $a += @('--lang', $Global:AppLang) }
    Start-Process "$Global:TestDir\OKSnap.exe" -ArgumentList $a | Out-Null
    for ($i = 0; $i -lt 50 -and -not (Find-Win 'OKSnapMain'); $i++) { Start-Sleep -Milliseconds 100 }
    Start-Sleep -Milliseconds 500
}
function Stop-App {
    $m = Get-Main
    if ($m) { [void][UiH]::PostMessageW($m, 0x0111, [IntPtr]203, [IntPtr]::Zero) }
    Start-Sleep -Milliseconds 800
}
function Get-Wins {
    $p = Get-AppProc
    if (-not $p) { return @() }
    foreach ($h in [UiH]::Windows([uint32]$p.Id)) {
        [pscustomobject]@{ H = $h; Class = [UiH]::Cls($h); Title = [UiH]::Txt($h); Visible = [UiH]::IsWindowVisible($h) }
    }
}
function Get-Main { (Get-Wins | Where-Object { $_.Class -eq 'OKSnapMain' } | Select-Object -First 1).H }
function Show-Main { [void][UiH]::PostMessageW((Get-Main), 0x8002, [IntPtr]::Zero, [IntPtr]::Zero); Start-Sleep -Milliseconds 500 }
function Find-Win($cls, $title) {
    $w = Get-Wins | Where-Object { $_.Class -eq $cls -and $_.Visible -and (-not $title -or $_.Title -like $title) } | Select-Object -First 1
    if ($w) { return $w.H } else { return $null }
}
function Send-Cmd([int]$id, $to) {
    if (-not $to) { $to = Get-Main }
    [void][UiH]::PostMessageW($to, 0x0111, [IntPtr]$id, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 600
}
# Klik v klientských souřadnicích (fyzické px).
function Send-Click($h, [int]$x, [int]$y, [switch]$Right) {
    $lp = [UiH]::Lp($x, $y)
    [void][UiH]::SendMessageW($h, 0x0200, [IntPtr]::Zero, $lp)
    if ($Right) {
        [void][UiH]::PostMessageW($h, 0x0204, [IntPtr]2, $lp); [void][UiH]::PostMessageW($h, 0x0205, [IntPtr]0, $lp)
    } else {
        [void][UiH]::PostMessageW($h, 0x0201, [IntPtr]1, $lp); [void][UiH]::PostMessageW($h, 0x0202, [IntPtr]0, $lp)
    }
    Start-Sleep -Milliseconds 500
}
function Save-Win($h, $name) {
    if (-not $h) { return "$name : okno nenalezeno" }
    $path = Join-Path $Global:ShotDir "$name.png"
    $size = [UiH]::Shot($h, $path)
    $c = New-Object UiH+RECT; [void][UiH]::GetClientRect($h, [ref]$c)
    "$name : $size, klient $($c.R)x$($c.B), dpi $([UiH]::GetDpiForWindow($h)) -> $path"
}
