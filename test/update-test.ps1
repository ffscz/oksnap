# Kontrola nové verze: ověření podepsaného OKSnap.update (--verify-update) a dotaz na místní server.
# Vyžaduje testovací build (build.cmd <out> test) v build\test a PowerShell 7. Výstup: řádky OK/CHYBA.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\ui-harness.ps1"
$root = Split-Path $PSScriptRoot
$exe = Join-Path $Global:TestDir 'OKSnap.exe'
$work = Join-Path $Global:TestDir 'upd'
Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
New-Item -ItemType Directory $work | Out-Null
$script:fail = 0
function Check($name, $ok) { if ($ok) { "OK     $name" } else { "CHYBA  $name"; $script:fail++ } }

$key = [Security.Cryptography.ECDsa]::Create()
$read = 0
$key.ImportPkcs8PrivateKey([Convert]::FromBase64String((Get-Content "$PSScriptRoot\update\test-key.txt" -Raw).Trim()), [ref]$read)
function Sign([string]$body, [int]$id = 1) {
    $s = $key.SignData([Text.Encoding]::ASCII.GetBytes($body), [Security.Cryptography.HashAlgorithmName]::SHA256,
                       [Security.Cryptography.DSASignatureFormat]::IeeeP1363FixedFieldConcatenation)
    $body + "sig $id " + [Convert]::ToHexString($s).ToLowerInvariant() + "`n"
}
function Body([string]$ver, [long]$size, [string]$sha) { "oksnap-update 1`nversion $ver`nfile OKSnap.exe`nsize $size`nsha256 $sha`n" }

# Malé „exe“ jako předmět podpisu (verify-update kontroluje jen velikost a hash).
$payload = [byte[]](1..200 | ForEach-Object { [byte]($_ % 256) })
$sha = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($payload)).ToLowerInvariant()
$good = Sign (Body '9.0.0' $payload.Length $sha)

function Verify([string]$name, $manifest, [int]$expect, [byte[]]$exeBytes = $payload, [switch]$NoExe) {
    $d = Join-Path $work ("v-" + [Guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory $d | Out-Null
    if ($null -ne $manifest) {
        $b = if ($manifest -is [byte[]]) { $manifest } else { [Text.Encoding]::ASCII.GetBytes($manifest) }
        [IO.File]::WriteAllBytes((Join-Path $d 'OKSnap.update'), $b)
    }
    if (-not $NoExe) { [IO.File]::WriteAllBytes((Join-Path $d 'OKSnap.exe'), $exeBytes) }
    $out = & $exe --verify-update $d | Out-String
    Check "$name (kód $LASTEXITCODE, čekáno $expect)" ($LASTEXITCODE -eq $expect)
}

"--- ověření souboru"
Verify 'platný podpis a exe' $good 0
Verify 'platný podpis bez exe (exe neověřeno)' $good 4 -NoExe
Verify 'chybí OKSnap.update' $null 1
Verify 'exe změněné' $good 3 ([byte[]]($payload + 0))
Verify 'exe jiný bajt' $good 3 ([byte[]](@(0) + $payload[1..199]))
Verify 'změněná verze po podpisu' ($good -replace 'version 9.0.0', 'version 9.0.1') 2
Verify 'CRLF' ($good -replace "`n", "`r`n") 2
Verify 'BOM' ([byte[]](@(0xEF, 0xBB, 0xBF) + [Text.Encoding]::ASCII.GetBytes($good))) 2
Verify 'velká písmena v podpisu' ($good -replace '(sig 1 )(.*)', { $_.Groups[1].Value + $_.Groups[2].Value.ToUpperInvariant() }) 2
Verify 'podpis 63 B' ($good -replace '..\n$', "`n") 2
Verify 'neznámý klíč 2' (Sign (Body '9.0.0' $payload.Length $sha) 2) 2
Verify 'řádek navíc za podpisem' ($good + "x`n") 2
Verify 'bez posledního LF' ($good.TrimEnd("`n")) 2
Verify 'podepsaný 6. řádek' (Sign ((Body '9.0.0' $payload.Length $sha) + "extra 1`n")) 2
Verify 'úvodní nula ve verzi' (Sign (Body '09.0.0' $payload.Length $sha)) 2
Verify 'verze o 4 číslech' (Sign (Body '9.0.0.1' $payload.Length $sha)) 2
Verify 'velikost 0' (Sign (Body '9.0.0' 0 $sha)) 2
Verify 'velikost nad 8 MB' (Sign (Body '9.0.0' 8388609 $sha)) 2
Verify 'sha256 velkými' (Sign (Body '9.0.0' $payload.Length $sha.ToUpperInvariant())) 2
Verify 'jiný název souboru' (Sign ((Body '9.0.0' $payload.Length $sha) -replace 'file OKSnap.exe', 'file ..\evil.exe')) 2
Verify 'soubor nad 1 KB' ($good + ('#' * 1100)) 1
Verify 'nesprávná velikost v manifestu' (Sign (Body '9.0.0' ($payload.Length + 1) $sha)) 3

"--- podpis skriptem tools\sign-update.ps1 (testovací klíč) a ověření skutečného exe"
$sd = Join-Path $work 'sign'
pwsh -NoProfile -File "$root\tools\sign-update.ps1" -TestExe $exe -TestVersion 9.0.0 -TestOut $sd
Copy-Item $exe (Join-Path $sd 'OKSnap.exe')
$out = & $exe --verify-update $sd | Out-String
Check "sign-update.ps1 + verify-update (kód $LASTEXITCODE)" ($LASTEXITCODE -eq 0 -and $out -match 'odpovídá|matches')

"--- dotaz na místní server (OKSNAP_UPDATE_URL, --update-now)"
[IO.File]::WriteAllText((Join-Path $work 'ok.update'), $good)
[IO.File]::WriteAllText((Join-Path $work 'old.update'), (Sign (Body '0.1.0' $payload.Length $sha)))
[IO.File]::WriteAllText((Join-Path $work 'bad.update'), ($good -replace 'version 9.0.0', 'version 9.9.9'))
[IO.File]::WriteAllText((Join-Path $work 'big.update'), ($good + ('#' * 2000)))
$port = Get-Random -Minimum 20000 -Maximum 40000
$srv = Start-Process python -ArgumentList @('-I', "$PSScriptRoot\update\server.py", $port, $work) -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 800
$ini = Join-Path $Global:TestDir 'oksnap.ini'
function Ini([string]$k) {
    $m = [regex]::Match((Get-Content $ini -Raw -Encoding Unicode), "(?ms)^\[Update\].*?^$k=([^\r\n]*)")
    if ($m.Success) { $m.Groups[1].Value } else { '' }
}
function Set-UpdateIni([string]$check = '0') {
    $t = Get-Content $ini -Raw -Encoding Unicode
    $t = [regex]::Replace($t, '(?ms)^\[Update\][^\[]*', '')
    $t = $t.TrimEnd() + "`r`n[Update]`r`nCheck=$check`r`nAsked=1`r`nLastCheck=0`r`nLatest=`r`nNotified=`r`n"
    Set-Content $ini $t -Encoding Unicode -NoNewline
}
function Probe([string]$path, [string]$expectLatest, [bool]$expectSuccess, [string]$name) {
    Stop-App
    Set-UpdateIni '1'   # zapnutá kontrola: jen tehdy se novější verze oznamuje
    $env:OKSNAP_UPDATE_URL = "http://127.0.0.1:$port/$path"
    Start-Process $exe -ArgumentList @('--instance', 'Test', '--update-now') | Out-Null
    $env:OKSNAP_UPDATE_URL = $null
    for ($i = 0; $i -lt 40 -and -not (Find-Win 'OKSnapMain'); $i++) { Start-Sleep -Milliseconds 100 }
    Start-Sleep -Seconds 3
    Stop-App
    $latest = Ini 'Latest'
    $last = Ini 'LastCheck'
    Check "$name (Latest='$latest', LastCheck $(if ($last -ne '0') { 'nastaven' } else { 'beze změny' }))" (
        $latest -eq $expectLatest -and (($last -ne '0') -eq $expectSuccess))
}
try {
    Probe 'ok' '9.0.0' $true 'novější verze'
    Check "bublina oznámena (Notified='$(Ini 'Notified')')" ((Ini 'Notified') -eq '9.0.0')
    Probe 'redirect' '9.0.0' $true 'přesměrování bez cookie'
    Probe 'old' '' $true 'starší verze'
    Probe 'bad' '' $false 'neplatný podpis'
    Probe 'big' '' $false 'příliš velká odpověď'
    Probe '404' '' $false 'stav 404'
    Probe 'html' '' $false 'HTML se stavem 200'
    Probe 'loop' '' $false 'nekonečné přesměrování'
} finally {
    Stop-Process -Id $srv.Id -ErrorAction SilentlyContinue
    Set-UpdateIni
}
$key.Dispose()
""
if ($script:fail) { "SELHALO: $script:fail" } else { "VŠE OK" }
