# Podvržený oksnap.ini vedle exe, obsazený mutex, velké obrázky a paměť historie Zpět.
# Vše v build\test\slab: kopie testovacího exe (přenosný režim) a vlastní složka místo %APPDATA%\OKSnap.
# „Síťová“ složka je \\?\C:\...: pro aplikaci neznámá cesta bez písmene disku, ale test nic neposílá po síti.
param([string]$Exe = (Join-Path (Split-Path $PSScriptRoot) 'build\test\OKSnap.exe'), [string]$Dir = 'slab', [string[]]$Cast = @('ini', 'mutex', 'pamet'))
. "$PSScriptRoot\ui-harness.ps1"
Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
public static class Slab {
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
    static uint Crc(byte[] b) { uint c = 0xFFFFFFFF; foreach (byte x in b) { c ^= x; for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? 0xEDB88320 ^ (c >> 1) : c >> 1; } return c ^ 0xFFFFFFFF; }
    static void Be(Stream s, uint v) { s.Write(new byte[] { (byte)(v >> 24), (byte)(v >> 16), (byte)(v >> 8), (byte)v }); }
    static void Chunk(Stream s, string t, byte[] d) { Be(s, (uint)d.Length); var b = new byte[4 + d.Length]; Encoding.ASCII.GetBytes(t).CopyTo(b, 0); d.CopyTo(b, 4); s.Write(b); Be(s, Crc(b)); }
    // Černobílé PNG (1 bit na pixel): malý soubor, v paměti 4 bajty na pixel.
    public static void Png(string path, int w, int h) {
        var z = new MemoryStream();
        using (var c = new ZLibStream(z, CompressionLevel.Fastest, true)) { var row = new byte[1 + (w + 7) / 8]; for (int y = 0; y < h; y++) c.Write(row); }
        using (var f = File.Create(path)) {
            f.Write(new byte[] { 0x89, 0x50, 0x4E, 0x47, 13, 10, 26, 10 });
            var hd = new MemoryStream(); Be(hd, (uint)w); Be(hd, (uint)h); hd.Write(new byte[] { 1, 0, 0, 0, 0 });
            Chunk(f, "IHDR", hd.ToArray()); Chunk(f, "IDAT", z.ToArray()); Chunk(f, "IEND", new byte[0]);
        }
    }
}
'@
$base = Join-Path $Global:TestDir $Dir
if (Test-Path $base) { Remove-Item -Recurse -Force $base }
$Global:TestDir = "$base\app"                      # harness hledá jen procesy z této složky
$profil = "$base\profil"; $cil = "$base\cil"
New-Item -ItemType Directory -Force $Global:TestDir, $profil, $cil | Out-Null
Copy-Item $Exe "$Global:TestDir\OKSnap.exe"
$ini = "$Global:TestDir\oksnap.ini"; $pini = "$profil\oksnap.ini"
$env:OKSNAP_PROFILE = $profil
$script:fail = 0
function Check($ok, $name) { if ($ok) { "OK     $name" } else { "CHYBA  $name"; $script:fail++ } }
function Text($folder, $auto = 1, $sound = '') {
    "[General]`r`nFirstRunDone=1`r`n[Update]`r`nAsked=1`r`n[Hotkeys]`r`nWarnConflicts=0`r`n[Capture]`r`nAutoCopy=0`r`nHideBefore=0`r`nDelayMs=0`r`nLastMode=1`r`nLastLeft=0`r`nLastTop=0`r`nLastRight=16`r`nLastBottom=16`r`n" +
    "[Sounds]`r`nEnabled=0`r`n$(if ($sound) { "SaveMode=2`r`nSaveFile=$sound`r`n" })[Save]`r`nAutoSave=$auto`r`nFolder=$folder`r`n"
}
function Put($path, $text) { Set-Content -LiteralPath $path -Value $text -Encoding Unicode -NoNewline }
function Val($path, $key) { if (Test-Path $path) { $m = Select-String -LiteralPath $path -Pattern "^$key=(.*)$" -Encoding Unicode | Select-Object -First 1; if ($m) { $m.Matches[0].Groups[1].Value } } }
function Wait-For([scriptblock]$b, [int]$ms = 6000) { $t = [Environment]::TickCount64 + $ms; do { $r = & $b; if ($r) { return $r }; Start-Sleep -Milliseconds 50 } while ([Environment]::TickCount64 -lt $t) }
function Launch([string[]]$more) { $script:proc = Start-Process "$Global:TestDir\OKSnap.exe" -ArgumentList (@('--instance', $Dir, '--lang', 'cs') + $more) -PassThru; [void](Wait-For { Get-Main }) }
function Dialog([int]$ms = 1200) { Wait-For { Find-Win '#32770' } $ms }
function Answer($d, [int]$id) { [void][UiH]::PostMessageW($d, 0x0111, [IntPtr]$id, [Slab]::GetDlgItem($d, $id)); [void](Wait-For { -not (Find-Win '#32770') } 3000) }
function Quit { $m = Get-Main; if ($m) { [void][UiH]::PostMessageW($m, 0x0111, [IntPtr]203, [IntPtr]::Zero) }; if ($script:proc -and -not $script:proc.WaitForExit(4000)) { $script:proc.Kill() }; Get-Process OKSnap -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$Global:TestDir\*" } | Stop-Process -Force }
# Zachytí 16 x 16 px a vrátí počet souborů, které přibyly v cílové složce (hned se mažou).
function Snap { [void][UiH]::PostMessageW((Get-Main), 0x0111, [IntPtr]104, [IntPtr]::Zero); [void](Wait-For { Get-ChildItem $cil } 1500); Start-Sleep -Milliseconds 150; $n = @(Get-ChildItem $cil).Count; Remove-Item "$cil\*"; $n }

try {
if ($Cast -contains 'ini') {
    $sit = "\\?\$cil"
    '--- cizí složka v přenosném ini'
    Put $ini (Text $sit); Launch; $d = Dialog
    Check $d 'program se zeptá, než cizí složku použije'
    if ($d) { Save-Win $d 'slab-dotaz'; Check ((Snap) -eq 0) 'během dotazu se nic neuloží'; Answer $d 7 }
    Check ((Snap) -eq 0) 'odpověď Ne: snímek do cizí složky neodešel'
    Quit; Check ((Val $ini 'Folder') -ne $sit -and (Val $ini 'AutoSave') -eq '0') "odpověď Ne se uložila (AutoSave=$(Val $ini 'AutoSave'))"

    Put $ini (Text $sit); Launch; $d = Dialog
    if ($d) { [void][UiH]::SendMessageW((Get-Main), 0x0016, [IntPtr]1, [IntPtr]::Zero) }   # vypnutí Windows bez odpovědi
    $script:proc.Kill(); $script:proc.WaitForExit()
    Check ($d -and (Val $ini 'Folder') -eq $sit -and (Val $ini 'AutoSave') -eq '1') 'vypnutí počítače během dotazu nastavení nezmění'

    Put $ini ((Text $sit) -replace 'FirstRunDone=1', "FirstRunDone=1`r`nCloseToTray=0"); Launch; $d = Dialog
    if ($d) { [void][UiH]::PostMessageW((Get-Main), 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); [void]$script:proc.WaitForExit(4000) }
    Check ($d -and $script:proc.HasExited -and (Val $ini 'Folder') -eq $sit -and (Val $ini 'AutoSave') -eq '1') 'zavření programu během dotazu nastavení nezmění'
    Quit

    Put $ini (Text $sit); Launch; $d = Dialog; if ($d) { Answer $d 6 }
    Check ($d -and (Snap) -eq 1) 'odpověď Ano: ukládá se do složky'
    Quit; Launch; $d2 = Dialog
    Check ($d -and -not $d2 -and (Snap) -eq 1) 'po Ano se příště neptá a ukládá'
    Quit

    Remove-Item $pini -ErrorAction SilentlyContinue
    Put $pini (Text $sit); Put $ini (Text $sit); Launch; $d = Dialog
    Check (-not $d -and (Snap) -eq 1) 'ini zkopírované z profilu uživatele: bez dotazu'
    Quit
    Remove-Item $pini, $ini; Put $pini (Text $sit); Launch; $d = Dialog
    Check (-not $d -and (Snap) -eq 1) 'bez přenosného režimu se síťová složka používá jako dřív'
    Quit; Remove-Item $pini
    Put $ini (Text $cil); Launch; $d = Dialog
    Check (-not $d -and (Snap) -eq 1) 'přenosné ini s místní složkou: bez dotazu'
    Quit

    '--- zvuk z cizí složky'
    Put $ini (Text $cil 0 "$sit\x.wav"); Launch; Quit
    Check ((Val $ini 'SaveFile') -eq '' -and (Val $ini 'SaveMode') -eq '1') "cizí zvuk se nepoužije (SaveMode=$(Val $ini 'SaveMode'))"
    Put $ini (Text $cil 0 "$cil\x.wav"); Launch; Quit
    Check ((Val $ini 'SaveFile') -eq "$cil\x.wav" -and (Val $ini 'SaveMode') -eq '2') 'místní zvuk zůstává'

    '--- ini stažené z internetu'
    foreach ($z in 3, 0) {
        Put $pini (Text $cil 0); Put $ini (Text $cil 1); Set-Content -LiteralPath $ini -Stream Zone.Identifier -Value "[ZoneTransfer]`r`nZoneId=$z"
        Launch; if ($z -eq 3) { Save-Win (Get-Main) 'slab-internet' }; $n = Snap; Quit
        if ($z -eq 3) { Check ($n -eq 0) 'ini z internetu se nepoužije' } else { Check ($n -eq 1) 'ini odblokované nebo místní se použije' }
        Remove-Item $ini, $pini -ErrorAction SilentlyContinue
    }
}
if ($Cast -contains 'mutex') {
    '--- jediná instance'
    Put $ini (Text $cil 0)
    $m = [Threading.Mutex]::new($true, "Local\OKSnapSingleInstance$Dir")
    $t = [Environment]::TickCount64; Launch
    Check (Get-Main) "obsazený mutex bez okna: program se spustil za $([Environment]::TickCount64 - $t) ms"
    Quit
    # Zůstane po souběžných spuštěních právě jedna kopie? (počká, až se počet ustálí)
    function Jedna([int]$n) {
        $p = 1..$n | ForEach-Object { Start-Process "$Global:TestDir\OKSnap.exe" -ArgumentList '--instance', $Dir -PassThru }
        Start-Sleep -Milliseconds 3500; [void](Wait-For { @($p | Where-Object { -not $_.HasExited }).Count -le 1 } 4000); Start-Sleep -Milliseconds 300
        $zije = @($p | Where-Object { -not $_.HasExited }); $script:proc = $zije | Select-Object -First 1
        $zije | Select-Object -Skip 1 | ForEach-Object { $_.Kill() }; Quit; $zije.Count
    }
    $k = Jedna 3; Check ($k -eq 1) "obsazený mutex a tři spuštění naráz: běží $k"
    $m2 = [Threading.Mutex]::new($true, "Local\OKSnapSingleInstance$Dir.run")
    Launch; $d = Dialog 7000; if ($d) { Save-Win $d 'slab-bezi'; [void][UiH]::PostMessageW($d, 0x0111, [IntPtr]2, [IntPtr]::Zero) }
    Check ($d -and $script:proc.WaitForExit(3000)) 'obsazené oba mutexy: program to řekne, neskončí tiše'
    $m2.Dispose(); $m.Dispose(); Quit
    $sec = [Security.AccessControl.MutexSecurity]::new(); $sec.SetSecurityDescriptorSddlForm('D:P(A;;GA;;;SY)'); $novy = $false
    $m = [Threading.MutexAcl]::Create($true, "Local\OKSnapSingleInstance$Dir", [ref]$novy, $sec)
    $k = Jedna 2; Check ($k -eq 1) "mutex s cizími právy a dvě spuštění: běží $k"
    $m.Dispose()
    Launch; $prvni = $script:proc; $t = [Environment]::TickCount64
    $druhy = Start-Process "$Global:TestDir\OKSnap.exe" -ArgumentList '--instance', $Dir -PassThru
    Check ($druhy.WaitForExit(2000) -and -not $prvni.HasExited) 'druhé spuštění jen ukáže běžící okno a skončí'
    Quit
    $k = Jedna 4; Check ($k -eq 1) "čtyři spuštění naráz: běží $k"
}
if ($Cast -contains 'pamet') {
    '--- velké obrázky'
    Put $ini (Text $cil 0)
    function Mem { $script:proc.Refresh(); [math]::Round($script:proc.PrivateMemorySize64 / 1MB) }
    [Slab]::Png("$base\obri.png", 11000, 10000); [Slab]::Png("$base\velky.png", 6000, 6000)
    "       obri.png: $([math]::Round((Get-Item "$base\obri.png").Length / 1KB)) KB na disku, 420 MB v paměti"
    foreach ($id in 7, 6) {
        Launch '--image', "$base\obri.png"; $d = Dialog 4000; $pred = Mem
        if ($d) { if ($id -eq 7) { Save-Win $d 'slab-velky' }; Answer $d $id }
        Start-Sleep -Milliseconds 700; $po = Mem
        if ($id -eq 7) { Check ($d -and $pred -lt 200 -and $po -lt 200) "110 Mpx: dotaz předem, po Ne se nenačte ($pred MB, $po MB)" }
        else { Check ($d -and $po -gt 400) "110 Mpx: po Ano se otevře ($po MB)" }
        Quit
    }
    Launch '--image', "$base\velky.png"; $d = Dialog 1500; $jeden = Mem
    1..10 | ForEach-Object { [void][UiH]::SendMessageW((Get-Main), 0x0111, [IntPtr]229, [IntPtr]::Zero) }
    $po = Mem
    Check (-not $d -and $jeden -gt 130) "36 Mpx se otevře bez dotazu ($jeden MB)"
    Check ($po -gt 600 -and $po -lt 1300) "po 10 úpravách drží historie Zpět strop 1 GB ($po MB)"
    1..3 | ForEach-Object { [void][UiH]::SendMessageW((Get-Main), 0x0111, [IntPtr]207, [IntPtr]::Zero) }
    Save-Win (Get-Main) 'slab-zpet'
    Quit
}
} finally { Quit; Remove-Item Env:OKSNAP_PROFILE; Remove-Item -Recurse -Force $base -ErrorAction SilentlyContinue }
"Chyb: $script:fail"
exit [int]($script:fail -gt 0)
