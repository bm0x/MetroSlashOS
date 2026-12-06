param(
  [string]$Port = "COM5",
  [int]$Baud = 460800
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
Push-Location $Root
try {
  $Esptool = Get-ChildItem ".tools\data\packages\esp32\tools\esptool_py" -Recurse -Filter "esptool.exe" | Select-Object -First 1 -ExpandProperty FullName
  $BootApp0 = Get-ChildItem ".tools\data\packages\esp32\hardware\esp32" -Recurse -Filter "boot_app0.bin" | Select-Object -First 1 -ExpandProperty FullName

  $BootloaderBin = Join-Path $Root "build\bootloader\bootloader.ino.bootloader.bin"
  $PartitionsBin = Join-Path $Root "build\bootloader\bootloader.ino.partitions.bin"
  $FactoryAppBin = Join-Path $Root "build\bootloader\bootloader.ino.bin"
  $Ota0OsBin     = Join-Path $Root "build\os\os.ino.bin"

  foreach ($f in @($Esptool, $BootApp0, $BootloaderBin, $PartitionsBin, $FactoryAppBin, $Ota0OsBin)) {
    if (-not $f -or -not (Test-Path $f)) {
      throw "Archivo requerido no encontrado: $f (ejecuta primero scripts\build.ps1)"
    }
  }

  Write-Host "=== Flasheando Nothing-Metro OS (16MB Flash) en $Port @ $Baud ===" -ForegroundColor Cyan
  Write-Host "  0x000000 -> ESP32-S3 2nd-stage bootloader"
  Write-Host "  0x008000 -> Tabla de particiones 16MB (factory 2MB + ota_0 6MB + ota_1 6MB)"
  Write-Host "  0x00e000 -> otadata (boot_app0.bin -> arranca factory Mini-Bootloader)"
  Write-Host "  0x010000 -> Nothing-Metro Mini-Bootloader (factory)"
  Write-Host "  0x210000 -> Nothing-Metro OS v1.0 (ota_0)"

  & $Esptool --chip esp32s3 --port $Port --baud $Baud `
    --before default-reset --after hard-reset write-flash -z `
    --flash-mode dio --flash-freq 80m --flash-size 16MB `
    0x0 $BootloaderBin `
    0x8000 $PartitionsBin `
    0xe000 $BootApp0 `
    0x10000 $FactoryAppBin `
    0x210000 $Ota0OsBin

  if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
  Write-Host "`n[OK] Flasheo completado exitosamente en $Port!" -ForegroundColor Green
} finally {
  Pop-Location
}
