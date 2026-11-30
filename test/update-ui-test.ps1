# Snímky UI kontroly nové verze (cs i en): dotaz pro přecházející uživatele, první spuštění se zaškrtávátkem,
# okno O aplikaci se stavem „K dispozici je verze“, Nastavení (Obecné) a stavový řádek po oznámení.
# Vyžaduje testovací build v build\test a soubory z update-test.ps1 (build\test\upd). Snímky: test\ui\walk\upd-*.png
. "$PSScriptRoot\ui-harness.ps1"
$work = "$Global:TestDir\upd"
$ini = "$Global:TestDir\oksnap.ini"
$port = Get-Random -Minimum 20000 -Maximum 40000
$srv = Start-Process python -ArgumentList @('-I', "$PSScriptRoot\update\server.py", $port, $work) -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 800
function Prep([string]$asked, [string]$firstRun) {
    $t = Get-Content $ini -Raw -Encoding Unicode
    $t = [regex]::Replace($t, '(?m)^Asked=\d', "Asked=$asked")
    $t = [regex]::Replace($t, '(?m)^FirstRunDone=\d', "FirstRunDone=$firstRun")
    $t = [regex]::Replace($t, '(?m)^(Notified|Latest)=.*$', '$1=')
    Set-Content $ini $t -Encoding Unicode -NoNewline
}
function Close-Dialogs {
    for ($i = 0; $i -lt 3; $i++) {
        $td = Get-Wins | Where-Object { $_.Class -eq '#32770' -and $_.Visible } | Select-Object -First 1
        if (-not $td) { break }
        [void][UiH]::PostMessageW($td.H, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
        Start-Sleep -Milliseconds 500
    }
    $d = Find-Win 'OKSnapImageDialog'
    if ($d) { [void][UiH]::PostMessageW($d, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero); Start-Sleep -Milliseconds 500 }
}
function Run([string]$lang, [string[]]$extra) {
    $env:OKSNAP_UPDATE_URL = "http://127.0.0.1:$port/ok"
    Start-Process "$Global:TestDir\OKSnap.exe" -ArgumentList (@('--instance', 'Test', '--lang', $lang) + $extra) | Out-Null
    $env:OKSNAP_UPDATE_URL = $null
    for ($i = 0; $i -lt 40 -and -not (Find-Win 'OKSnapMain'); $i++) { Start-Sleep -Milliseconds 100 }
    Start-Sleep -Seconds 2
}
function Quit { Close-Dialogs; Stop-App; if (Get-AppProc) { Get-AppProc | Stop-Process -Force } }
try {
    Quit
    foreach ($lang in 'cs', 'en') {
        Prep '0' '1'; Run $lang @()
        $td = Get-Wins | Where-Object { $_.Class -eq '#32770' -and $_.Visible } | Select-Object -First 1
        if ($td) { Save-Win $td.H "upd-ask-$lang" } else { "upd-ask-$lang : dotaz se neukázal" }
        Quit

        Prep '0' '0'; Run $lang @()
        $td = Get-Wins | Where-Object { $_.Class -eq '#32770' -and $_.Visible } | Select-Object -First 1
        if ($td) { Save-Win $td.H "upd-first-$lang" } else { "upd-first-$lang : dialog se neukázal" }
        Quit

        Prep '1' '1'; Run $lang @('--update-now')
        Save-Win (Get-Main) "upd-main-$lang"
        Send-Cmd 214   # O aplikaci
        Start-Sleep -Milliseconds 500
        Save-Win (Find-Win 'OKSnapImageDialog') "upd-about-$lang"
        Close-Dialogs
        Send-Cmd 216   # Nastavení
        Start-Sleep -Milliseconds 700
        $s = Get-Wins | Where-Object { $_.Visible -and $_.Class -ne 'OKSnapMain' -and $_.Class -notlike 'tooltips*' } | Select-Object -First 1
        if ($s) { Save-Win $s.H "upd-settings-$lang"; [void][UiH]::PostMessageW($s.H, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero); Start-Sleep -Milliseconds 500 }
        Quit
    }
} finally {
    Prep '1' '1'
    Stop-Process -Id $srv.Id -ErrorAction SilentlyContinue
}
"text-check:"
Get-Content "$Global:ShotDir\text-check.log" -Encoding utf8 -ErrorAction SilentlyContinue | Select-Object -Last 10
"chybejici preklady:"
Get-Content "$Global:ShotDir\i18n-chybi.log" -Encoding utf8 -ErrorAction SilentlyContinue | Select-Object -Last 10
