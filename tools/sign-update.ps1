# Podpis vydání OKSnap: vytvoří OKSnap.update (podepsaný manifest) pro koncept vydání na GitHubu.
#
# Vydání (spouští se v terminálu, potvrzuje člověk; klíč dostane jen tento proces):
#   python C:\Users\artpc\OneDrive\_DEV\doppler\sec.py run prd --only OKSNAP_UPDATE_SIGNING_KEY -- pwsh -NoProfile -File tools\sign-update.ps1 -Tag v0.1.3
# Záložním klíčem (id 2, jen po úniku hlavního; klíč z Bitwardenu do proměnné OKSNAP_UPDATE_SIGNING_KEY_BACKUP):
#   ... -File tools\sign-update.ps1 -Tag v0.1.3 -KeyId 2
# Postup: stáhne OKSnap.exe a .sha256 z konceptu, ověří hash, verzi, attestaci původu (gh attestation verify)
# a že exe není testovací build; ukáže commit, změny od minulého vydání a čeká na potvrzení verze.
# Pak podepíše, ověří podpis i obsah souboru v .NET a nahraje OKSnap.update ke konceptu.
# Stažené exe se v procesu s klíčem nikdy nespouští (mohlo by číst jeho paměť); kontrolu programem
# OKSnap (--verify-update) udělejte po skončení skriptu starší, důvěryhodnou kopií, viz výpis na konci.
#
# Testy (bez GitHubu, testovacím klíčem):
#   pwsh -File tools\sign-update.ps1 -TestExe build\test\OKSnap.exe -TestVersion 9.0.0 -TestOut build\test\upd [-TestKeyId 1]
# Vyžaduje PowerShell 7.
[CmdletBinding(DefaultParameterSetName = 'Release')]
param(
    [Parameter(ParameterSetName = 'Release', Mandatory)][ValidatePattern('^v(0|[1-9]\d{0,3})\.(0|[1-9]\d{0,3})\.(0|[1-9]\d{0,3})$')][string]$Tag,
    [Parameter(ParameterSetName = 'Release')][ValidateSet(1, 2)][int]$KeyId = 1,
    [Parameter(ParameterSetName = 'Test', Mandatory)][string]$TestExe,
    [Parameter(ParameterSetName = 'Test', Mandatory)][string]$TestVersion,
    [Parameter(ParameterSetName = 'Test', Mandatory)][string]$TestOut,
    [Parameter(ParameterSetName = 'Test')][int]$TestKeyId = 1
)
$ErrorActionPreference = 'Stop'
if ($PSVersionTable.PSVersion.Major -lt 7) { throw 'Potřebuji PowerShell 7 (pwsh).' }
$root = Split-Path $PSScriptRoot
$repo = 'ffscz/oksnap'

# Klíč jen z proměnné prostředí a hned obě smazat (podřízené procesy je nezdědí).
$keyB64 = if ($KeyId -eq 2) { $env:OKSNAP_UPDATE_SIGNING_KEY_BACKUP } else { $env:OKSNAP_UPDATE_SIGNING_KEY }
Remove-Item Env:OKSNAP_UPDATE_SIGNING_KEY, Env:OKSNAP_UPDATE_SIGNING_KEY_BACKUP -ErrorAction SilentlyContinue

function Get-IncKey([string]$block, [int]$id) {
    $inc = Get-Content (Join-Path $root 'src\update_key.inc') -Raw
    $parts = [regex]::Split($inc, '#else')
    $text = if ($block -eq 'test') { $parts[0] } else { $parts[1] }
    $m = [regex]::Match($text, "\{ $id, \{([^}]*)\}")
    if (-not $m.Success) { throw "Klíč $id ($block) v src/update_key.inc chybí." }
    (($m.Groups[1].Value -split ',') | ForEach-Object { $_.Trim() -replace '^0x', '' }) -join ''
}

# Manifest přesně podle src/update.cpp: ASCII, LF, pět řádků a řádek s podpisem.
function New-Manifest([byte[]]$exeBytes, [string]$version, [string]$pkcs8, [int]$keyId, [string]$expectPub) {
    $sha = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($exeBytes)).ToLowerInvariant()
    $body = "oksnap-update 1`nversion $version`nfile OKSnap.exe`nsize $($exeBytes.Length)`nsha256 $sha`n"
    $ec = [Security.Cryptography.ECDsa]::Create()
    try {
        $read = 0
        $ec.ImportPkcs8PrivateKey([Convert]::FromBase64String($pkcs8), [ref]$read)
        $p = $ec.ExportParameters($false)
        if ($p.Curve.Oid.Value -ne '1.2.840.10045.3.1.7') { throw 'Klíč není P-256.' }
        $pub = [Convert]::ToHexString([byte[]]($p.Q.X + $p.Q.Y)).ToLowerInvariant()
        if ($pub -ne $expectPub) { throw "Soukromý klíč nepatří ke klíči $keyId v src/update_key.inc." }
        $sig = $ec.SignData([Text.Encoding]::ASCII.GetBytes($body), [Security.Cryptography.HashAlgorithmName]::SHA256,
                            [Security.Cryptography.DSASignatureFormat]::IeeeP1363FixedFieldConcatenation)
    } finally { $ec.Dispose() }
    if ($sig.Length -ne 64) { throw 'Podpis nemá 64 B.' }
    [Text.Encoding]::ASCII.GetBytes($body + "sig $keyId " + [Convert]::ToHexString($sig).ToLowerInvariant() + "`n")
}

# Nezávislá kontrola hotového souboru veřejným klíčem (stejná pravidla jako UpdateVerifyManifest v C++).
function Test-Manifest([byte[]]$man, [byte[]]$exeBytes, [string]$version, [int]$keyId, [string]$pubHex) {
    $text = [Text.Encoding]::ASCII.GetString($man)
    $lines = $text.Split("`n")
    if ($lines.Count -ne 7 -or $lines[6] -ne '' -or $text.Contains("`r")) { throw 'Manifest nemá 6 řádků s LF.' }
    $body = ($lines[0..4] -join "`n") + "`n"
    $sha = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($exeBytes)).ToLowerInvariant()
    $expect = "oksnap-update 1`nversion $version`nfile OKSnap.exe`nsize $($exeBytes.Length)`nsha256 $sha`n"
    if ($body -cne $expect) { throw 'Obsah manifestu neodpovídá exe.' }
    if ($lines[5] -notmatch "^sig $keyId ([0-9a-f]{128})$") { throw 'Řádek s podpisem má špatný tvar.' }
    $sig = [Convert]::FromHexString($Matches[1])
    $pub = [Convert]::FromHexString($pubHex)
    $p = [Security.Cryptography.ECParameters]::new()
    $p.Curve = [Security.Cryptography.ECCurve]::CreateFromValue('1.2.840.10045.3.1.7')
    $p.Q = [Security.Cryptography.ECPoint]@{ X = $pub[0..31]; Y = $pub[32..63] }
    $ec = [Security.Cryptography.ECDsa]::Create($p)
    try {
        $ok = $ec.VerifyData([Text.Encoding]::ASCII.GetBytes($body), $sig, [Security.Cryptography.HashAlgorithmName]::SHA256,
                             [Security.Cryptography.DSASignatureFormat]::IeeeP1363FixedFieldConcatenation)
    } finally { $ec.Dispose() }
    if (-not $ok) { throw 'Podpis nesouhlasí s veřejným klíčem.' }
}

if ($PSCmdlet.ParameterSetName -eq 'Test') {
    $key = (Get-Content (Join-Path $root 'test\update\test-key.txt') -Raw).Trim()
    New-Item -ItemType Directory -Force $TestOut | Out-Null
    $bytes = [IO.File]::ReadAllBytes((Resolve-Path $TestExe))
    $man = New-Manifest $bytes $TestVersion $key $TestKeyId (Get-IncKey 'test' 1)
    Test-Manifest $man $bytes $TestVersion $TestKeyId (Get-IncKey 'test' 1)
    [IO.File]::WriteAllBytes((Join-Path $TestOut 'OKSnap.update'), $man)
    return
}

# ---------------------------------------------------------------- vydání
if (-not $keyB64) { throw "Chybí klíč $KeyId v proměnné prostředí: spusť přes sec.py run prd --only OKSNAP_UPDATE_SIGNING_KEY (klíč 2: OKSNAP_UPDATE_SIGNING_KEY_BACKUP)." }
if ([Console]::IsInputRedirected) { throw 'Potvrzení musí zadat člověk v terminálu (vstup je přesměrovaný).' }
$version = $Tag.Substring(1)

$rel = gh release view $Tag --repo $repo --json isDraft,assets | ConvertFrom-Json
if (-not $rel.isDraft) { throw "Vydání $Tag už je zveřejněné; podepisuje se jen koncept." }
if ($rel.assets.name -contains 'OKSnap.update') { throw "Koncept $Tag už OKSnap.update má." }

$dir = Join-Path ([IO.Path]::GetTempPath()) ("oksnap-podpis-" + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory $dir | Out-Null
try {
    gh release download $Tag --repo $repo --pattern OKSnap.exe --pattern OKSnap.exe.sha256 --dir $dir
    if ($LASTEXITCODE) { throw 'Stažení konceptu selhalo.' }
    $exe = Join-Path $dir 'OKSnap.exe'
    $bytes = [IO.File]::ReadAllBytes($exe)
    $sha = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
    $published = (Get-Content (Join-Path $dir 'OKSnap.exe.sha256') -Raw).Trim()
    if ($sha -ne $published.ToUpperInvariant()) { throw 'SHA-256 exe neodpovídá OKSnap.exe.sha256.' }
    $pv = (Get-Item $exe).VersionInfo.ProductVersion
    if ($pv -ne $version) { throw "Exe má verzi $pv, tag je $Tag." }
    $hex = [Convert]::ToHexString($bytes)
    if ($hex.Contains((Get-IncKey 'test' 1).ToUpperInvariant())) { throw 'Exe obsahuje testovací klíč (testovací build).' }
    $pubHex = Get-IncKey 'release' $KeyId
    if (-not $hex.Contains($pubHex.ToUpperInvariant())) { throw "Exe neobsahuje veřejný klíč $KeyId." }

    git -C $root fetch --tags --quiet origin
    $commit = (git -C $root rev-list -n 1 $Tag).Trim()
    if ($LASTEXITCODE -or -not $commit) { throw "Tag $Tag v gitu chybí." }
    gh attestation verify $exe --repo $repo --signer-workflow "$repo/.github/workflows/build.yml" `
        --source-ref "refs/tags/$Tag" --source-digest $commit | Out-Host
    if ($LASTEXITCODE) { throw 'Attestace původu neodpovídá (exe nepostavil build.yml z tohoto tagu).' }

    $prev = (gh release list --repo $repo --exclude-drafts --limit 1 --json tagName | ConvertFrom-Json).tagName
    ''
    "Verze:   $version"
    "Commit:  $commit"
    "SHA-256: $sha"
    "Velikost: $($bytes.Length) B"
    if ($prev) {
        "Změny od $prev"
        git -C $root log --oneline "$prev..$Tag" | Out-Host
        git -C $root diff --stat "$prev..$Tag" | Out-Host
    }
    ''
    $answer = Read-Host "Zkontrolujte změny. Pro podpis napište verzi ($version)"
    if ($answer.Trim() -ne $version) { throw 'Nepotvrzeno, nic nepodepsáno.' }

    $man = New-Manifest $bytes $version $keyB64 $KeyId $pubHex
    $keyB64 = $null
    Test-Manifest $man $bytes $version $KeyId $pubHex
    [IO.File]::WriteAllBytes((Join-Path $dir 'OKSnap.update'), $man)
    gh release upload $Tag (Join-Path $dir 'OKSnap.update') --repo $repo
    if ($LASTEXITCODE) { throw 'Nahrání OKSnap.update selhalo.' }
    "OKSnap.update (klíč $KeyId) nahrán ke konceptu $Tag a ověřen veřejným klíčem."
    ''
    'Teď, po skončení tohoto příkazu (klíč už v paměti nebude), ověřte koncept programem OKSnap:'
    "  gh release download $Tag --repo $repo --pattern OKSnap.exe --pattern OKSnap.update --dir `$env:TEMP\oksnap-$version"
    "  & <nainstalovaný OKSnap.exe> --verify-update `$env:TEMP\oksnap-$version | Out-Host   # čeká se kód 0"
    "Zveřejnění: gh release edit $Tag --draft=false --latest"
} finally {
    $keyB64 = $null
    Remove-Item -Recurse -Force $dir -ErrorAction SilentlyContinue
}
