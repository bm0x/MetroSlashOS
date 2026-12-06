param(
  [int]$Port = 8787
)
$ErrorActionPreference = 'Stop'
$script = Join-Path $PSScriptRoot "metronet_pro.mjs"
Write-Host "Iniciando MetroNet PRO (Chromium 800x388 RGB565 Bridge) en puerto $Port..." -ForegroundColor Cyan
& node $script $Port
