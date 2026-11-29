# Okno O aplikaci: otevření, snímek, Kopírovat informace (obsah schránky), zavření Esc.
# Použití: about-test.ps1 -Lang cs|en -Theme 1|2  (1 světlý, 2 tmavý)
param([string]$Lang = 'cs', [int]$Theme = 1)
. "$PSScriptRoot\ui-harness.ps1"
$ini = "$Global:TestDir\oksnap.ini"
Stop-App
$t = Get-Content $ini -Encoding Unicode
$t = $t -replace '^Theme=\d+', "Theme=$Theme"
Set-Content $ini $t -Encoding Unicode
$Global:AppLang = $Lang
Start-App
Send-Cmd 214   # ID_ABOUT
Start-Sleep -Milliseconds 400
$d = Find-Win 'OKSnapImageDialog'
"titulek: $([UiH]::Txt($d))"
Save-Win $d "130-about-$Lang-$Theme"
$dpi = [UiH]::GetDpiForWindow($d)
$c = New-Object UiH+RECT; [void][UiH]::GetClientRect($d, [ref]$c)
function Px([int]$v) { [int]($v * $dpi / 96) }
Set-Clipboard -Value 'prazdne'
Send-Click $d (Px 60) ($c.B - (Px 32))   # Kopírovat informace
Start-Sleep -Milliseconds 300
"schranka:"
Get-Clipboard
Save-Win $d "131-about-$Lang-$Theme-zkopirovano"
[void][UiH]::PostMessageW($d, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero)   # Esc
Start-Sleep -Milliseconds 500
"po Esc otevreno: $([bool](Find-Win 'OKSnapImageDialog'))"
"text-check:"
Get-Content "$Global:ShotDir\text-check.log" -Encoding utf8 -ErrorAction SilentlyContinue | Select-Object -Last 10
"chybejici preklady:"
Get-Content "$Global:ShotDir\i18n-chybi.log" -Encoding utf8 -ErrorAction SilentlyContinue
Stop-App
