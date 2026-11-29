# Systémový dialog tisku (PrintDialog.exe ve Windows 11): otevřít, násilně zavřít, pak ukončit aplikaci.
# Ověřuje, že se ovladač tiskárny načte a že aplikace po zrušení tisku normálně skončí.
# -Dir: složka s exe a INI (výchozí build\test).
param([string]$Dir = (Join-Path (Split-Path $PSScriptRoot) 'build\test'))
. "$PSScriptRoot\ui-harness.ps1"
$Global:TestDir = $Dir
Add-Type -Namespace W4 -Name U -MemberDefinition '[DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr h);'
Get-AppProc | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep 1
$before = @(Get-Process PrintDialog -ErrorAction SilentlyContinue | ForEach-Object Id)
Start-App
Send-Cmd 103; Start-Sleep 3; Show-Main
Send-Cmd 206; Start-Sleep 2
$dlg = (Get-Wins | Where-Object { $_.Visible -and $_.Class -eq 'OKSnapImageDialog' } | Select-Object -First 1).H
$dpi = [UiH]::GetDpiForWindow($dlg); function Px([int]$v) { [int]($v * $dpi / 96) }
$c = New-Object UiH+RECT; [void][UiH]::GetClientRect($dlg, [ref]$c)
Send-Click $dlg ($c.R - (Px 20) - (Px 128) - (Px 66)) ($c.B - (Px 32))   # Tisknout
$pd = $null
for ($i = 0; $i -lt 60 -and -not $pd; $i++) { Start-Sleep -Milliseconds 250; $pd = Get-Process PrintDialog -ErrorAction SilentlyContinue | Where-Object { $_.Id -notin $before } | Select-Object -First 1 }
$p = Get-AppProc
"PrintDialog: $([bool]$pd), ovladac v procesu: $(($p.Modules | Where-Object { $_.ModuleName -match '^hp' } | ForEach-Object ModuleName) -join ', ')"
if ($pd) { Stop-Process -Id $pd.Id -Force; Start-Sleep 2 }
"po zavreni dialogu: hlavni okno povolene $([W4.U]::IsWindowEnabled((Get-Main)))"
[void][UiH]::PostMessageW((Get-Main), 0x0111, [IntPtr]203, [IntPtr]::Zero)   # Ukončit
for ($i = 0; $i -lt 20 -and (Get-AppProc); $i++) { Start-Sleep -Milliseconds 500 }
"ukonceno do 10 s: $(-not (Get-AppProc))"
Get-AppProc | Stop-Process -Force -ErrorAction SilentlyContinue
