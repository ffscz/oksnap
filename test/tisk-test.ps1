# Dialog Tisk: záhlaví a zápatí v náhledu, rozbalovací volba orientace.
. "$PSScriptRoot\ui-harness.ps1"
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class UiT {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, string l);
}
'@
$d = Find-Win 'OKSnapImageDialog'
$eds = [UiH]::Children($d) | Where-Object { [UiH]::Cls($_) -eq 'Edit' }
[void][UiT]::SendMessageW($eds[2], 0x000C, [IntPtr]::Zero, 'Snímek {soubor}, {datum} {cas}')
[void][UiT]::SendMessageW($eds[3], 0x000C, [IntPtr]::Zero, 'Strana {stranka} z {stranek}, {sirka} x {vyska} px')
Start-Sleep -Milliseconds 600
Save-Win $d '112-tisk-zahlavi'
# Orientace: klik na rozbalovací volbu (klientské souřadnice = okno minus rámeček 8, titulek 33)
Send-Click $d (884 - 8) (187 - 33)
Start-Sleep -Milliseconds 600
Get-Wins | Where-Object Visible | ForEach-Object { "$($_.Class) | $($_.Title)" }
$pop = Find-Win 'OKSnapPopup'
if (-not $pop) { $pop = (Get-Wins | Where-Object { $_.Visible -and $_.Class -notin 'OKSnapMain', 'OKSnapImageDialog' } | Select-Object -First 1).H }
if ($pop) { Save-Win $pop '113-tisk-orientace-volby' }
