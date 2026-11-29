# Přepnutí jazyka v Nastavení, OK, dotaz na restart, Ano: aplikace se má znovu spustit v cílovém jazyce.
param([int]$Downs = 2)
. "$PSScriptRoot\ui-harness.ps1"
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class UiJ {
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
$s = Find-Win 'OKSnapSettings'
if (-not $s) { Start-App; Send-Cmd 216; Start-Sleep 1; $s = Find-Win 'OKSnapSettings' }
$pane = [UiH]::Children($s) | Where-Object { [UiH]::Cls($_) -eq 'OKSnapSettingsPane' } | Select-Object -First 1
Send-Click $pane (928 - 273) (121 - 33)
Start-Sleep -Milliseconds 500
$m = Find-Win '#32768'
for ($i = 0; $i -lt $Downs; $i++) { [void][UiH]::PostMessageW($m, 0x0100, [IntPtr]0x28, [IntPtr]::Zero); Start-Sleep -Milliseconds 200 }
[void][UiH]::PostMessageW($m, 0x0100, [IntPtr]0x0D, [IntPtr]::Zero)
Start-Sleep -Milliseconds 600
Save-Win $s '123-jazyk-vybran'
$old = (Get-AppProc).Id
Send-Click $s (727 - 8) (748 - 33)   # OK
$mb = $null
for ($i = 0; $i -lt 20 -and -not $mb; $i++) { Start-Sleep -Milliseconds 250; $mb = (Get-Wins | Where-Object { $_.Class -eq '#32770' -and $_.Visible } | Select-Object -First 1).H }
Save-Win $mb '124-jazyk-restart-dotaz'
[void][UiJ]::SendMessageW([UiJ]::GetDlgItem($mb, 6), 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
for ($i = 0; $i -lt 40; $i++) { Start-Sleep -Milliseconds 250; $p = Get-AppProc; if ($p -and $p.Id -ne $old -and (Find-Win 'OKSnapMain')) { break } }
Start-Sleep 1
"stary PID $old, novy PID $((Get-AppProc).Id), stary bezi: $([bool](Get-Process -Id $old -ErrorAction SilentlyContinue))"
Get-Content "$Global:TestDir\oksnap.ini" -Encoding Unicode | Select-String 'Language'
Save-Win (Get-Main) '125-po-restartu'
