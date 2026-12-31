# Posouvání dlouhého a širokého obrázku v náhledu: kolečko, zprávy posuvníku, tažení plátna.
# Vyžaduje testovací build (build.cmd build\test test). Čte skutečné pixely plátna, ne jen polohu posuvníku.
# Zprávy se posílají přímo oknu testovací instance, kurzor uživatele se nehýbe.
. "$PSScriptRoot\ui-harness.ps1"
if (-not ('Sb' -as [type])) {
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class Sb {
    [StructLayout(LayoutKind.Sequential)] public struct SI { public uint cb, mask; public int min, max; public uint page; public int pos, track; }
    [DllImport("user32.dll")] public static extern bool GetScrollInfo(IntPtr h, int bar, ref SI si);
    [DllImport("user32.dll")] public static extern int GetWindowLongW(IntPtr h, int i);
    public static int Pos(IntPtr h, int bar) { var s = new SI(); s.cb = 28; s.mask = 0x17; GetScrollInfo(h, bar, ref s); return s.pos; }
    public static int Max(IntPtr h, int bar) { var s = new SI(); s.cb = 28; s.mask = 0x17; GetScrollInfo(h, bar, ref s); return Math.Max(0, s.max - (int)s.page + 1); }
}
'@
}
Add-Type -AssemblyName System.Drawing
$Global:Chyby = 0
function Check($ok, $txt) { if ($ok) { "OK    $txt" } else { $Global:Chyby++; "CHYBA $txt" } }

# Barva řádku kóduje jeho číslo (R = y / 256, G = y % 256), sloupce podobně v B: z pixelu jde poznat, co je vidět.
function New-Img($path, $w, $h) {
    $b = New-Object Drawing.Bitmap $w, $h, ([Drawing.Imaging.PixelFormat]::Format32bppRgb)
    $d = $b.LockBits((New-Object Drawing.Rectangle 0, 0, $w, $h), 'WriteOnly', $b.PixelFormat)
    $row = New-Object int[] $w
    for ($y = 0; $y -lt $h; $y++) {
        $c = (([int][Math]::Floor($y / 256)) -shl 16) -bor (($y % 256) -shl 8) -bor 200
        [Array]::Fill($row, $c)
        [Runtime.InteropServices.Marshal]::Copy($row, 0, [IntPtr]::Add($d.Scan0, $y * $d.Stride), $w)
    }
    $b.UnlockBits($d); $b.Save($path, [Drawing.Imaging.ImageFormat]::Png); $b.Dispose()
}
# Číslo řádku obrázku vykresleného uprostřed plátna, čteno ze snímku okna.
function Get-Row($canvas) {
    $r = New-Object UiH+RECT; [void][UiH]::GetWindowRect($canvas, [ref]$r)
    $b = New-Object Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T)
    $g = [Drawing.Graphics]::FromImage($b); $dc = $g.GetHdc(); [void][UiH]::PrintWindow($canvas, $dc, 2); $g.ReleaseHdc($dc); $g.Dispose()
    $p = $b.GetPixel([int]($b.Width / 2), [int]($b.Height / 2)); $b.Dispose()
    if ($p.B -ne 200) { return -1 }
    return $p.R * 256 + $p.G
}
# Posouvá se právě plátno? Jen při posouvání odpoví plátno na WM_SETCURSOR hodnotou 1 (kurzor posunu).
function Test-Pan($canvas) { [int][UiH]::SendMessageW($canvas, 0x0020, $canvas, [IntPtr]1) -eq 1 }
function Start-Img($img, $zoom) {
    Get-AppProc | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 300
    Start-Process "$Global:TestDir\OKSnap.exe" -ArgumentList @('--instance', 'Posun', '--image', $img, '--zoom', $zoom) | Out-Null
    for ($i = 0; $i -lt 50 -and -not (Find-Win 'OKSnapMain'); $i++) { Start-Sleep -Milliseconds 100 }
    Start-Sleep -Milliseconds 700
    return ([UiH]::Children((Get-Main)) | Where-Object { [UiH]::Cls($_) -eq 'OKSnapCanvas' } | Select-Object -First 1)
}
$ini = "$Global:TestDir\oksnap.ini"
$puvodni = if (Test-Path $ini) { [IO.File]::ReadAllBytes($ini) } else { $null }
[IO.File]::WriteAllText($ini, "[General]`r`nLanguage=1`r`nFirstRunDone=1`r`n[Update]`r`nAsked=1`r`n[Hotkeys]`r`nWarnConflicts=0`r`n", [Text.Encoding]::Unicode)
try {
foreach ($t in @(@{ n = 'dlouhy'; w = 500; h = 6000; z = 100 }, @{ n = 'dlouhy siroky'; w = 2600; h = 6000; z = 100 }, @{ n = 'dlouhy zmenseny'; w = 1400; h = 12000; z = 50 }, @{ n = 'dlouhy zvetseny'; w = 300; h = 3000; z = 200 })) {
    $img = Join-Path $Global:ShotDir "posun-$($t.w)x$($t.h).png"
    New-Img $img $t.w $t.h
    $c = Start-Img $img $t.z
    "--- $($t.n) $($t.w)x$($t.h) při $($t.z) %, max posun $([Sb]::Max($c, 1))"
    [void][UiH]::SendMessageW($c, 0x0115, [IntPtr]6, [IntPtr]::Zero)   # --zoom drží střed obrázku, začít shora
    $r0 = Get-Row $c
    $wheel = [IntPtr]((-120) -shl 16)
    1..5 | ForEach-Object { [void][UiH]::SendMessageW($c, 0x020A, $wheel, [IntPtr]::Zero) }
    $p1 = [Sb]::Pos($c, 1); $r1 = Get-Row $c
    $cekano = $r0 + $p1 * 100 / $t.z
    Check ($p1 -gt 0 -and [Math]::Abs($r1 - $cekano) -le 3) "kolečko: posun $p1, uprostřed řádek $r0 -> $r1 (čekáno $cekano)"
    Start-Sleep -Milliseconds 300
    Check ([Sb]::Pos($c, 1) -eq $p1) "po chvíli posun zůstal $([Sb]::Pos($c, 1))"
    [void][UiH]::SendMessageW($c, 0x0115, [IntPtr]3, [IntPtr]::Zero)
    $p2 = [Sb]::Pos($c, 1); $r2 = Get-Row $c
    Check ($p2 -gt $p1 -and [Math]::Abs($r2 - ($r0 + $p2 * 100 / $t.z)) -le 3) "stránka dolů: posun $p2, řádek $r2"
    [void][UiH]::SendMessageW($c, 0x0115, [IntPtr]6, [IntPtr]::Zero); [void][UiH]::SendMessageW($c, 0x0115, [IntPtr]8, [IntPtr]::Zero)
    # Tažení jezdce se tu netestuje: smyčka Windows na poslané zprávy nereaguje ani u obyčejného okna, zkouší ho člověk.
    # Tažení plátna myší
    [void][UiH]::SendMessageW($c, 0x0115, [IntPtr]6, [IntPtr]::Zero)
    [void][UiH]::SendMessageW($c, 0x0201, [IntPtr]1, [UiH]::Lp(200, 400))
    [void][UiH]::SendMessageW($c, 0x0200, [IntPtr]1, [UiH]::Lp(200, 150)); $tah = [Sb]::Pos($c, 1)
    $panDlouhy = Test-Pan $c
    [void][UiH]::SendMessageW($c, 0x0202, [IntPtr]0, [UiH]::Lp(200, 150))
    Check ($panDlouhy -and -not (Test-Pan $c)) "posouvání běží jen při stisknutém tlačítku"
    Check ([Math]::Abs([Sb]::Pos($c, 1) - 250) -le 2 -and $tah -eq [Sb]::Pos($c, 1)) "tažení plátna o 250: posun $([Sb]::Pos($c, 1))"
    # Konec: poslední řádky obrázku musí jít zobrazit celé nad plovoucí lištou
    [void][UiH]::SendMessageW($c, 0x0115, [IntPtr]7, [IntPtr]::Zero)
    $pk = [Sb]::Pos($c, 1); $rk = Get-Row $c; $cekano = $r0 + $pk * 100 / $t.z
    Check ($pk -eq [Sb]::Max($c, 1) -and [Math]::Abs($rk - $cekano) -le 3) "na konec: posun $pk z $([Sb]::Max($c, 1)), uprostřed řádek $rk (čekáno $cekano)"
    # Celá dráha po 97 px: na každé poloze musí být vidět správné řádky
    $spatne = @()
    [void][UiH]::SendMessageW($c, 0x0115, [IntPtr]6, [IntPtr]::Zero)
    for ($k = 0; $k -lt 200 -and [Sb]::Pos($c, 1) -lt [Sb]::Max($c, 1); $k++) {
        [void][UiH]::SendMessageW($c, 0x0115, [IntPtr]($(if ($k % 2) { 1 } else { 3 })), [IntPtr]::Zero)
        $q = [Sb]::Pos($c, 1); $rr = Get-Row $c
        if ([int]($r0 + $q * 100 / $t.z) % 256 -in 0..4 + 251..255) { continue }   # hranice barevného kódu, vyhlazení ji zprůměruje
        if ([Math]::Abs($rr - ($r0 + $q * 100 / $t.z)) -gt 3) { $spatne += "$q->$rr" }
    }
    Check ($k -gt 2 -and -not $spatne) "průchod celým obrázkem, $k poloh, špatně: $($spatne -join ' ')"
    # Přizpůsobit oknu (ID_ZOOMFIT): posuvníky zmizí a kliknutí do plátna nesmí začít posouvat
    [void][UiH]::SendMessageW((Get-Main), 0x0111, [IntPtr]238, [IntPtr]::Zero); Start-Sleep -Milliseconds 150
    $styl = [Sb]::GetWindowLongW($c, -16) -band 0x300000
    [void][UiH]::SendMessageW($c, 0x0201, [IntPtr]1, [UiH]::Lp(60, 300)); $tah = Test-Pan $c
    [void][UiH]::SendMessageW($c, 0x0202, [IntPtr]0, [UiH]::Lp(60, 300))
    Check ($styl -eq 0 -and -not $tah) "přizpůsobeno: posuvníky $styl, posouvání po kliknutí $tah"
}
} finally {
    Get-AppProc | Stop-Process -Force -ErrorAction SilentlyContinue
    if ($puvodni) { [IO.File]::WriteAllBytes($ini, $puvodni) } else { Remove-Item $ini -ErrorAction SilentlyContinue }
}
"Chyb: $Global:Chyby"
exit $Global:Chyby
