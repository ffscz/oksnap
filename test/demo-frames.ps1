# Snímky hlavního okna pro animovanou ukázku v README (tools\make_demo_gif.py).
# Vykreslí okno mimo obrazovku (--render v testovacím buildu), plochu uživatele nesnímá.
param(
    [string]$Demo = (Join-Path (Split-Path $PSScriptRoot) 'build\shots-demo-crop.png'),
    [string]$Out = (Join-Path (Split-Path $PSScriptRoot) 'build\demo-frames')
)
$root = Split-Path $PSScriptRoot
$dir = "$root\build\shots"
New-Item -ItemType Directory -Force $dir, $Out | Out-Null
Copy-Item "$root\build\test\OKSnap.exe" $dir -Force
$ini = @"
[General]
Language=2
FirstRunDone=1
Theme=1
[Hotkeys]
WarnConflicts=0
"@
[IO.File]::WriteAllText("$dir\oksnap.ini", $ini, [Text.Encoding]::Unicode)

function Render([string]$name, [string]$theme, [int]$mode, [int]$zoom) {
    $a = @('--instance', 'Render', '--lang', 'en', $theme, '--mode', "$mode", '--size', '1200x720', '--image', $Demo)
    if ($zoom -gt 0) { $a += @('--zoom', "$zoom") }
    $a += @('--render', "$Out\$name.png")
    $p = Start-Process "$dir\OKSnap.exe" -ArgumentList $a -PassThru -Wait
    "$name : kod $($p.ExitCode)"
}

foreach ($m in 0..4) { Render "light-mode$m" '--light' $m 100 }
foreach ($z in 150, 200, 300) { Render "light-zoom$z" '--light' 1 $z }
Render 'dark-mode1' '--dark' 1 100
Render 'dark-zoom200' '--dark' 1 200
