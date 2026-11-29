# Krok 1: otevřít lupu a kapátko, nasnímat je a vypsat okna (souřadnice tlačítek pro další kroky).
param([string]$Krok = 'pruzkum')
. "$PSScriptRoot\ui-harness.ps1"

function Tool-Win($title) { (Get-Wins | Where-Object { $_.Class -eq 'OKSnapTool' -and $_.Visible -and $_.Title -like $title } | Select-Object -First 1).H }
function Rect($h) { $r = New-Object UiH+RECT; [void][UiH]::GetWindowRect($h, [ref]$r); "$($r.L),$($r.T),$($r.R),$($r.B)" }

Start-App
Show-Main
switch ($Krok) {
    'pruzkum' {
        Send-Cmd 141   # lupa
        Start-Sleep -Milliseconds 600
        Get-Wins | Where-Object Visible | ForEach-Object { "$($_.Class) | $($_.Title) | $(Rect $_.H)" }
        $l = Tool-Win '*'
        Save-Win $l '94-lupa'
    }
    'kapatko' {
        Send-Cmd 142
        Start-Sleep -Milliseconds 800
        Get-Wins | Where-Object Visible | ForEach-Object { "$($_.Class) | $($_.Title) | $(Rect $_.H)" }
        $p = Tool-Win 'Barva*'
        if (-not $p) { $p = Tool-Win '*' }
        Save-Win $p '100-kapatko-vybira'
        $ov = Find-Win 'OKSnapPickOverlay'
        "overlay: $ov $(if ($ov) { Rect $ov })"
        if ($ov) {
            Save-Win $ov '101-kapatko-overlay'
            # Klik na hlavní okno aplikace (modré tlačítko Zachytit) v souřadnicích overlaye
            $m = New-Object UiH+RECT; [void][UiH]::GetWindowRect((Get-Main), [ref]$m)
            $o = New-Object UiH+RECT; [void][UiH]::GetWindowRect($ov, [ref]$o)
            $x = $m.L + 180 - $o.L; $y = $m.B - 90 - $o.T
            "klik overlay $x,$y"
            Send-Click $ov $x $y
            Start-Sleep -Milliseconds 600
        }
        "overlay po kliku: $([bool](Find-Win 'OKSnapPickOverlay'))"
        Save-Win $p '102-kapatko-vybrano'
    }
    'zkratky' {
        $t = Tool-Win 'Kap*'; if ($t) { Send-Click $t 340 22 }
        Send-Cmd 216
        Start-Sleep -Milliseconds 800
        $s = Find-Win 'OKSnapSettings'
        Send-Click $s 132 215
        Get-Wins | Where-Object Visible | ForEach-Object { "$($_.Class) | $($_.Title) | $(Rect $_.H)" }
        [UiH]::Children($s) | ForEach-Object { "dite: $([UiH]::Cls($_)) $(Rect $_)" }
        Save-Win $s '103-zkratky'
    }
    'zmenit' {
        $s = Find-Win 'OKSnapSettings'
        $pane = [UiH]::Children($s) | Where-Object { [UiH]::Cls($_) -eq 'OKSnapSettingsPane' } | Select-Object -First 1
        $pr = New-Object UiH+RECT; [void][UiH]::GetWindowRect($pane, [ref]$pr)
        $sr = New-Object UiH+RECT; [void][UiH]::GetWindowRect($s, [ref]$sr)
        "pane offset $($pr.L - $sr.L),$($pr.T - $sr.T)"
        Send-Click $pane ($env:BX - ($pr.L - $sr.L)) ($env:BY - ($pr.T - $sr.T))
        Save-Win $s '104-zkratka-ceka'
        [void][UiH]::PostMessageW($pane, 0x0100, [IntPtr]0x51, [IntPtr]::Zero)   # Q bez modifikátoru: má odmítnout
        Start-Sleep -Milliseconds 500
        Save-Win $s '105-zkratka-odmitnuta'
        [void][UiH]::PostMessageW($pane, 0x0100, [IntPtr]0x78, [IntPtr]::Zero)   # F9: má přijmout
        Start-Sleep -Milliseconds 500
        Save-Win $s '106-zkratka-f9'
    }
    'dialogy' {
        Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class UiD {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, string l);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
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
        function Wait-Dlg($title) {
            for ($i = 0; $i -lt 40; $i++) {
                Start-Sleep -Milliseconds 250
                $d = Get-Wins | Where-Object { $_.Class -eq '#32770' -and $_.Visible -and (-not $title -or $_.Title -like $title) } | Select-Object -First 1
                if ($d) { return $d }
            }
        }
        function Fill-Ok($d, $text) {
            $ed = [UiD]::FirstEdit($d.H)
            [void][UiD]::SendMessageW($ed, 0x000C, [IntPtr]::Zero, $text)
            Start-Sleep -Milliseconds 300
            [void][UiD]::SendMessageW([UiD]::GetDlgItem($d.H, 1), 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
            Start-Sleep -Milliseconds 1200
        }
        # Zrušit nastavení (změna zkratky se nesmí uložit)
        $s = Find-Win 'OKSnapSettings'
        if ($s) { Send-Click $s 851 715; Start-Sleep -Milliseconds 500; "nastaveni zavreno: $(-not (Find-Win 'OKSnapSettings'))" }
        $dir = "$PSScriptRoot\ui\walk\soubory"
        New-Item -ItemType Directory -Force $dir | Out-Null
        Remove-Item "$dir\*" -Force -ErrorAction SilentlyContinue
        $src = "$PSScriptRoot\ui\walk\94-lupa.png"

        Send-Cmd 200   # Otevřít
        $d = Wait-Dlg
        "otevrit dialog: $($d.Title)"
        Save-Win $d.H '107-otevrit-dialog'
        Fill-Ok $d $src
        "titulek po otevreni: $([UiH]::Txt((Get-Main)))"
        Save-Win (Get-Main) '108-po-otevreni'

        foreach ($n in 'ulozeny.png', 'ulozeny.jpg', 'ulozeny.bmp') {
            Send-Cmd 201   # Uložit jako
            $d = Wait-Dlg
            "ulozit dialog: $($d.Title)"
            if ($n -eq 'ulozeny.png') { Save-Win $d.H '109-ulozit-dialog' }
            Fill-Ok $d "$dir\$n"
            $extra = Wait-Dlg
            if ($extra) { "dalsi dialog po ulozeni: $($extra.Title)"; Save-Win $extra.H "110-po-ulozeni-$n"; [void][UiD]::SendMessageW([UiD]::GetDlgItem($extra.H, 2), 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero) }
        }
        Get-ChildItem $dir | ForEach-Object {
            $b = [IO.File]::ReadAllBytes($_.FullName)[0..3] | ForEach-Object { $_.ToString('X2') }
            "$($_.Name) $($_.Length) B hlavicka $($b -join ' ')"
        }
        "titulek po ulozeni: $([UiH]::Txt((Get-Main)))"

        Send-Cmd 206   # Tisk
        $d = Wait-Dlg
        "tisk dialog: $($d.Title)"
        Save-Win $d.H '111-tisk-dialog'
        if ($d) { [void][UiD]::PostMessageW($d.H, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); Start-Sleep -Milliseconds 800 }
        "tisk dialog po zavreni: $([bool](Wait-Dlg 'Tisk*'))"
    }
    'lupa' {
        $l = Tool-Win 'Lupa'
        if (-not $l) { Send-Cmd 141; Start-Sleep -Milliseconds 600; $l = Tool-Win 'Lupa' }
        Send-Click $l 203 22; Save-Win $l '95-lupa-minus'
        Send-Click $l 299 22; Send-Click $l 299 22; Save-Win $l '96-lupa-plus2'
        Send-Click $l 194 430; Save-Win $l '97-lupa-bez-mrizky'
        Send-Click $l 33 430; Save-Win $l '98-lupa-nesleduje'
        Send-Click $l 194 430; Send-Click $l 33 430; Save-Win $l '99-lupa-zpet'
        Send-Click $l 340 22; Start-Sleep -Milliseconds 400
        "lupa po zavreni: $([bool](Tool-Win 'Lupa'))"
    }
}
