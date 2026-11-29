# Test podnabídky Uložený soubor: automatické uložení, přejmenování, smazání do koše.
. "$PSScriptRoot\ui-harness.ps1"
Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class UiF {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, string l);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowExW(IntPtr p, IntPtr a, string c, string t);
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p, EnumProc f, IntPtr l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    public static IntPtr FirstEdit(IntPtr dlg) {
        IntPtr found = IntPtr.Zero;
        EnumChildWindows(dlg, (h, l) => { var s = new StringBuilder(64); GetClassNameW(h, s, 64); if (s.ToString() == "Edit") { found = h; return false; } return true; }, IntPtr.Zero);
        return found;
    }
}
'@

$old = Get-AppProc
if ($old) { $old | Stop-Process -Force; Start-Sleep -Milliseconds 800 }   # testovací instance z minulého kroku (otevřené Nastavení)
$ini = "$Global:TestDir\oksnap.ini"
$dir = "$PSScriptRoot\ui\walk\soubory"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $dir | Out-Null
$bak = Get-Content $ini -Raw -Encoding Unicode
$t = $bak -replace '(?m)^AutoSave=\d', 'AutoSave=1' -replace '(?m)^Folder=.*$', "Folder=$dir"
Set-Content $ini $t -Encoding Unicode -NoNewline

$res = [ordered]@{}
try {
    Start-App
    Send-Cmd 103   # zachytit plochu
    Start-Sleep -Seconds 3
    $f = Get-ChildItem $dir -File | Select-Object -First 1
    $res['ulozeno'] = [bool]$f
    if (-not $f) { throw 'Snímek se neuložil' }
    $res['soubor'] = $f.Name

    # Přejmenovat
    Send-Cmd 247
    $dlg = [IntPtr]::Zero
    for ($i = 0; $i -lt 40 -and $dlg -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $dlg = [UiH]::FindWindowW('#32770', 'Přejmenovat soubor') }
    $res['dialog_prejmenovat'] = $dlg -ne [IntPtr]::Zero
    Save-Win $dlg '90-prejmenovat-dialog'
    $ed = [UiF]::FirstEdit($dlg)
    [void][UiF]::SendMessageW($ed, 0x000C, [IntPtr]::Zero, 'prejmenovany-test.png')
    Start-Sleep -Milliseconds 300
    $ok = [UiF]::GetDlgItem($dlg, 1)
    [void][UiF]::SendMessageW($ok, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)   # BM_CLICK
    Start-Sleep -Seconds 1
    $res['po_prejmenovani'] = (Get-ChildItem $dir -File | ForEach-Object Name) -join ', '
    Save-Win (Get-Main) '91-po-prejmenovani'

    # Smazat do koše
    Send-Cmd 248
    $mb = [IntPtr]::Zero
    for ($i = 0; $i -lt 40 -and $mb -eq [IntPtr]::Zero; $i++) {
        Start-Sleep -Milliseconds 250
        $mb = (Get-Wins | Where-Object { $_.Class -eq '#32770' } | Select-Object -First 1).H
    }
    $res['dialog_smazat'] = [bool]$mb
    Save-Win $mb '92-smazat-dotaz'
    $yes = [UiF]::GetDlgItem($mb, 6)
    [void][UiF]::SendMessageW($yes, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
    Start-Sleep -Seconds 1.5
    $res['po_smazani'] = @(Get-ChildItem $dir -File).Count
    Save-Win (Get-Main) '93-po-smazani'
} finally {
    Stop-App
    Start-Sleep -Milliseconds 800
    Set-Content $ini $bak -Encoding Unicode -NoNewline
}
$res | Format-Table -AutoSize | Out-String -Width 200
