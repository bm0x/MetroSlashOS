param([string]$Ip = "192.168.100.145")
$Exe = Join-Path (Split-Path -Parent $PSScriptRoot) "tools\pc_deck\MetroSlashDeck.exe"
if (-not (Test-Path $Exe)) {
  & (Join-Path (Split-Path -Parent $PSScriptRoot) "tools\pc_deck\build_deck.ps1")
}
Start-Process -FilePath $Exe -ArgumentList $Ip
