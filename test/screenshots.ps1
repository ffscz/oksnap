# Snímky aplikace pro README a GitHub (anglicky, bez soukromých dat).
# Používá testovací build v build\shots s vlastním čistým INI a ukázkový obrázek -Demo.
# Kurzor myši se krátce přesune nad okno aplikace (lupa, kapátko a info o okně ukazují, co je pod ním)
# a pak se vrátí zpět.
param(
    [string]$Demo = (Join-Path (Split-Path $PSScriptRoot) 'build\shots-demo-crop.png'),
    [string]$Out = (Join-Path (Split-Path $PSScriptRoot) 'build\shots-raw')
)
. "$PSScriptRoot\ui-harness.ps1"
$root = Split-Path $PSScriptRoot
$Global:TestDir = "$root\build\shots"
$Global:ShotDir = $Out
$Global:AppLang = 'en'
New-Item -ItemType Directory -Force $Global:TestDir, $Out | Out-Null
Copy-Item "$root\build\test\OKSnap.exe" $Global:TestDir -Force

if (-not ('Cur' -as [type])) {
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class Cur {
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool ScreenToClient(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
}
'@
}

function Write-Ini([int]$theme) {
    # UTF-16 LE s BOM jako aplikace; jen to, co se na snímcích ukáže jinak než výchozí.
    $ini = @"
[General]
Language=2
FirstRunDone=1
Theme=$theme
[Hotkeys]
WarnConflicts=0
[Capture]
RailMode=1
"@
    [IO.File]::WriteAllText("$Global:TestDir\oksnap.ini", $ini, [Text.Encoding]::Unicode)
}

function Render([string]$name, [string]$themeArg) {
    $a = @('--instance', 'Render', '--lang', 'en', $themeArg, '--mode', '1', '--size', '1200x720', '--image', $Demo, '--render', "$Out\$name.png")
    $p = Start-Process "$Global:TestDir\OKSnap.exe" -ArgumentList $a -PassThru -Wait
    "$name : kod $($p.ExitCode)"
}

Get-AppProc | Stop-Process -Force -ErrorAction SilentlyContinue
Write-Ini 1
Render 'main-light' '--light'
Render 'main-dark' '--dark'

# Interaktivní snímky: nástroje a nastavení (světlý motiv).
Start-App
Show-Main
$main = Get-Main
[void][UiH]::SetWindowPos($main, [IntPtr]::Zero, 200, 120, 1330, 810, 0x0004)
[void][Cur]::SetForegroundWindow($main)
Start-Sleep -Milliseconds 600
$saved = New-Object Cur+POINT
[void][Cur]::GetCursorPos([ref]$saved)
$c = New-Object UiH+RECT; [void][UiH]::GetClientRect($main, [ref]$c)
$dpi = [UiH]::GetDpiForWindow($main)
function Px([int]$v) { [int]($v * $dpi / 96) }
# Bod nad modrým tlačítkem Zachytit (vlevo dole) a bod nad oknem obecně.
$pt = New-Object Cur+POINT; $pt.X = (Px 150); $pt.Y = $c.B - (Px 62)
[void][Cur]::ClientToScreen($main, [ref]$pt)

function Tool-Win { (Get-Wins | Where-Object { $_.Class -eq 'OKSnapTool' -and $_.Visible } | Select-Object -First 1).H }
try {
    foreach ($t in @(@(141, 'tool-loupe'), @(142, 'tool-picker'))) {
        [void][Cur]::SetCursorPos($pt.X, $pt.Y)
        Send-Cmd $t[0]
        Start-Sleep -Milliseconds 1200
        $w = Tool-Win
        if ($t[0] -eq 142) {
            # Kapátko vybírá na překryvné vrstvě: klik na místě kurzoru barvu převezme.
            $ov = Find-Win 'OKSnapPickOverlay'
            if ($ov) {
                $q = New-Object Cur+POINT; [void][Cur]::GetCursorPos([ref]$q)
                $r = New-Object UiH+RECT; [void][UiH]::GetWindowRect($ov, [ref]$r)
                Send-Click $ov ($q.X - $r.L) ($q.Y - $r.T)
                Start-Sleep -Milliseconds 500
            }
        }
        Save-Win $w $t[1]
        if ($w) { [void][UiH]::PostMessageW($w, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
        Start-Sleep -Milliseconds 500
    }
    # Informace o okně: zaměřovač (vlevo nahoře v okně nástroje) přetáhnout nad plátno hlavního okna.
    Send-Cmd 143; Start-Sleep 1
    $w = Tool-Win
    $wd = [UiH]::GetDpiForWindow($w)
    $tx = [int](39 * $wd / 106); $ty = [int](79 * $wd / 106)
    $tp = New-Object Cur+POINT; $tp.X = $tx; $tp.Y = $ty; [void][Cur]::ClientToScreen($w, [ref]$tp)
    [void][Cur]::SetCursorPos($tp.X, $tp.Y)
    [void][UiH]::SendMessageW($w, 0x0201, [IntPtr]1, [UiH]::Lp($tx, $ty))
    Start-Sleep -Milliseconds 300
    $r = New-Object UiH+RECT; [void][UiH]::GetWindowRect($main, [ref]$r)
    $dx = $r.L + 700; $dy = $r.T + 300
    for ($k = 1; $k -le 10; $k++) {
        $x = [int]($tp.X + ($dx - $tp.X) * $k / 10); $y = [int]($tp.Y + ($dy - $tp.Y) * $k / 10)
        [void][Cur]::SetCursorPos($x, $y)
        $cp = New-Object Cur+POINT; $cp.X = $x; $cp.Y = $y; [void][Cur]::ScreenToClient($w, [ref]$cp)
        [void][UiH]::SendMessageW($w, 0x0200, [IntPtr]1, [UiH]::Lp($cp.X, $cp.Y))
        Start-Sleep -Milliseconds 60
    }
    Start-Sleep -Milliseconds 300
    [void][UiH]::SendMessageW($w, 0x0202, [IntPtr]0, [UiH]::Lp($cp.X, $cp.Y))
    Start-Sleep -Milliseconds 500
    Save-Win $w 'tool-wininfo'
    [void][UiH]::PostMessageW($w, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 500
} finally {
    [void][Cur]::SetCursorPos($saved.X, $saved.Y)
}

# Nastavení: karta Klávesové zkratky (index 4) a Zachycení (index 1).
Send-Cmd 216; Start-Sleep 1
$s = Find-Win 'OKSnapSettings'
foreach ($i in 4, 1) {
    Send-Click $s 132 (64 + 46 * $i - 33)
    Start-Sleep -Milliseconds 500
    Save-Win $s "settings-$i"
}
[void][UiH]::PostMessageW($s, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 500
Send-Cmd 214; Start-Sleep 1
Save-Win (Find-Win 'OKSnapImageDialog') 'about'
Get-AppProc | Stop-Process -Force -ErrorAction SilentlyContinue
