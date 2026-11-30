# Jednorázově vytvoří podpisové klíče aktualizací OKSnap (ECDSA P-256): hlavní a záložní.
# Soukromé klíče zapíše jen do složky mimo OneDrive (výchozí %LOCALAPPDATA%\OKSnapKlice), nikdy na konzoli.
# Veřejné klíče vypíše jako řádky pro src/update_key.inc.
#
# Po spuštění:
#   1. obsah obou souborů zkopírovat do Bitwardenu (zabezpečená poznámka),
#   2. hlavní klíč nahrát do Doppleru: python ...\doppler\vstup.py nahrat <cesta>\OKSNAP-PODPIS-prd.txt
#      (soubor se po ověření smaže),
#   3. soubor se záložním klíčem smazat (Remove-Item), záložní klíč zůstane jen v Bitwardenu.
# Vyžaduje PowerShell 7.
param(
    [string]$Out = (Join-Path $env:LOCALAPPDATA 'OKSnapKlice'),
    [switch]$Test   # testovací klíč pro test build: soukromý klíč není tajný, zapíše se do test\update\
)
$ErrorActionPreference = 'Stop'
if ($PSVersionTable.PSVersion.Major -lt 7) { throw 'Potřebuji PowerShell 7 (pwsh).' }

function New-Key {
    $k = [System.Security.Cryptography.ECDsa]::Create([System.Security.Cryptography.ECCurve+NamedCurves]::nistP256)
    $p = $k.ExportParameters($false)
    $pub = [byte[]]($p.Q.X + $p.Q.Y)
    $sha = [System.Security.Cryptography.SHA256]::HashData($pub)
    [pscustomobject]@{
        Private     = [Convert]::ToBase64String($k.ExportPkcs8PrivateKey())
        PublicHex   = [Convert]::ToHexString($pub).ToLowerInvariant()
        Fingerprint = [Convert]::ToHexString($sha, 0, 8).ToLowerInvariant()
        Inc         = '{ ' + (($pub | ForEach-Object { '0x{0:x2}' -f $_ }) -join ', ') + ' }'
    }
}

if ($Test) {
    $t = New-Key
    $dir = Join-Path (Split-Path $PSScriptRoot) 'test\update'
    New-Item -ItemType Directory -Force $dir | Out-Null
    [IO.File]::WriteAllText((Join-Path $dir 'test-key.txt'), $t.Private + "`n")
    "Testovací klíč (otisk $($t.Fingerprint)) zapsán do $dir\test-key.txt"
    "Řádek pro src/update_key.inc (větev OKSNAP_TESTHOOKS):"
    $t.Inc
    return
}

$full = [IO.Path]::GetFullPath($Out)
foreach ($v in 'OneDrive', 'OneDriveConsumer', 'OneDriveCommercial') {
    $od = [Environment]::GetEnvironmentVariable($v)
    if ($od -and $full.StartsWith([IO.Path]::GetFullPath($od), [StringComparison]::OrdinalIgnoreCase)) {
        throw "Složka $full je v OneDrive, klíče tam nepatří."
    }
}
New-Item -ItemType Directory -Force $full | Out-Null
$main = Join-Path $full 'OKSNAP-PODPIS-prd.txt'
$backup = Join-Path $full 'OKSNAP-ZALOZNI-KLIC.txt'
if ((Test-Path $main) -or (Test-Path $backup)) { throw "V $full už klíče jsou, nepřepisuji." }

$k1 = New-Key
$k2 = New-Key
$den = Get-Date -Format 'd. M. yyyy'
[IO.File]::WriteAllText($main, @"
# OKSnap: hlavní podpisový klíč aktualizací (ECDSA P-256, PKCS#8 base64), vytvořen $den.
# Veřejný klíč (id 1, X||Y): $($k1.PublicHex)
# Otisk: $($k1.Fingerprint)
# Celý tento soubor zkopírovat do Bitwardenu, pak nahrát do Doppleru (vstup.py nahrat), soubor se smaže.
OKSNAP_UPDATE_SIGNING_KEY=$($k1.Private)
"@.Replace("`r`n", "`n"))
[IO.File]::WriteAllText($backup, @"
# OKSnap: ZÁLOŽNÍ podpisový klíč aktualizací (ECDSA P-256, PKCS#8 base64), vytvořen $den.
# Použít jen při ztrátě nebo úniku hlavního klíče. Nepatří do Doppleru ani na GitHub, jen do Bitwardenu.
# Veřejný klíč (id 2, X||Y): $($k2.PublicHex)
# Otisk: $($k2.Fingerprint)
OKSNAP_UPDATE_SIGNING_KEY_BACKUP=$($k2.Private)
"@.Replace("`r`n", "`n"))

"Klíče zapsány do $full (OKSNAP-PODPIS-prd.txt, OKSNAP-ZALOZNI-KLIC.txt)."
"Otisk hlavního klíče: $($k1.Fingerprint), záložního: $($k2.Fingerprint)"
"Řádky pro src/update_key.inc:"
"    { 1, $($k1.Inc) },"
"    { 2, $($k2.Inc) },"
