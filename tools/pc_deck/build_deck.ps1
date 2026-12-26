$ErrorActionPreference = 'Stop'
$Dir = $PSScriptRoot
$Csc = "C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
if (-not (Test-Path $Csc)) { throw "No se encontro csc.exe en $Csc" }

Write-Host "[1/2] Compilando MetroSlashNative.dll (Win32 P/Invoke)..." -ForegroundColor Cyan
& $Csc /nologo /optimize+ /target:library /out:"$Dir\MetroSlashNative.dll" "$Dir\MetroSlashNative.cs"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "[2/2] Compilando MetroSlashDeck.exe (WinForms + System Tray)..." -ForegroundColor Cyan
& $Csc /nologo /optimize+ /target:winexe /r:"$Dir\MetroSlashNative.dll" /r:System.Windows.Forms.dll /r:System.Drawing.dll /out:"$Dir\MetroSlashDeck.exe" "$Dir\MetroSlashDeck.cs"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Get-Item "$Dir\MetroSlashNative.dll","$Dir\MetroSlashDeck.exe" | Select Name,Length | Format-Table -Auto
Write-Host "[OK] Listo! Ejecuta tools\pc_deck\MetroSlashDeck.exe (no se cierra y vive en la bandeja)." -ForegroundColor Green
