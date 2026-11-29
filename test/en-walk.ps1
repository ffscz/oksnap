# Anglická verze: snímky všech oken a nabídek do test\ui\walk\en-*.png.
. "$PSScriptRoot\ui-harness.ps1"
$Global:AppLang = 'en'
Start-App
function Close-Menu { $m = Find-Win '#32768'; if ($m) { [void][UiH]::PostMessageW($m, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero); Start-Sleep -Milliseconds 300; [void][UiH]::PostMessageW($m, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero); Start-Sleep -Milliseconds 300 } }
function Tool-Win { (Get-Wins | Where-Object { $_.Class -eq 'OKSnapTool' -and $_.Visible } | Select-Object -First 1).H }

# Nastavení: 7 karet
$s = Find-Win 'OKSnapSettings'
if (-not $s) { Send-Cmd 216; Start-Sleep 1; $s = Find-Win 'OKSnapSettings' }
$tabs = 'general', 'capture', 'save', 'sizes', 'keys', 'look', 'sounds'
for ($i = 0; $i -lt 7; $i++) {
    Send-Click $s 132 (64 + 46 * $i - 33)
    Start-Sleep -Milliseconds 400
    Save-Win $s "en-set-$i-$($tabs[$i])"
}
# Ukládání: dolů posunout (kolečko) pro spodní řádky
Send-Click $s 132 (156 - 33)
$pane = [UiH]::Children($s) | Where-Object { [UiH]::Cls($_) -eq 'OKSnapSettingsPane' } | Select-Object -First 1
for ($k = 0; $k -lt 6; $k++) { [void][UiH]::SendMessageW($pane, 0x020A, [IntPtr](-120 -shl 16), [UiH]::Lp(1400, 600)); Start-Sleep -Milliseconds 100 }
Start-Sleep -Milliseconds 300
Save-Win $s 'en-set-2-save-dole'
Send-Click $s (859 - 8) (748 - 33)   # Cancel
Start-Sleep -Milliseconds 500

# Nabídka Další (Ctrl+G je nastavení; nabídka přes tlačítko vpravo nahoře)
$main = Get-Main
Send-Click $main 771 70
Start-Sleep -Milliseconds 500
Save-Win (Find-Win '#32768') 'en-menu-more'
Close-Menu

# Zachycení: lišta s nápovědou při výběru oblasti a okna
foreach ($mode in 1, 2) {
    Send-Cmd (100 + $mode)
    Start-Sleep -Milliseconds 1200
    $ov = (Get-Wins | Where-Object { $_.Visible -and $_.Title -like 'OKSnap*' -and $_.Class -ne 'OKSnapMain' } | Select-Object -First 1).H
    if ($ov) { Save-Win $ov "en-capture-$mode"; [void][UiH]::PostMessageW($ov, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero) }
    Start-Sleep -Milliseconds 800
}
Show-Main

# Nástroje
for ($t = 0; $t -lt 4; $t++) {
    Send-Cmd (140 + $t)
    Start-Sleep -Milliseconds 900
    $w = Tool-Win
    Save-Win $w "en-tool-$t"
    $ov = Find-Win 'OKSnapPickOverlay'
    if ($ov) { [void][UiH]::PostMessageW($ov, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero); Start-Sleep -Milliseconds 400; Save-Win $w "en-tool-$t-b" }
    if ($w) { [void][UiH]::PostMessageW($w, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
    Start-Sleep -Milliseconds 400
}

# Snímek plochy, pak dialogy Rámeček, Kurzor, Tisk
Send-Cmd 103
Start-Sleep 3
Show-Main
Save-Win (Get-Main) 'en-main-image'
foreach ($c in @(@(233, 'frame'), @(234, 'cursor'), @(206, 'print'))) {
    Send-Cmd $c[0]
    Start-Sleep 1
    $d = Find-Win 'OKSnapImageDialog'
    Save-Win $d "en-dlg-$($c[1])"
    if ($d) { [void][UiH]::PostMessageW($d, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
    Start-Sleep -Milliseconds 500
}
"chybejici preklady:"
Get-Content "$Global:ShotDir\i18n-chybi.log" -Encoding utf8 -ErrorAction SilentlyContinue
"text-check:"
Get-Content "$Global:ShotDir\text-check.log" -Encoding utf8 -ErrorAction SilentlyContinue | Select-Object -Last 30
