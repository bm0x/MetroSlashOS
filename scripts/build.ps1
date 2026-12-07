param(
  [ValidateSet("all", "bootloader", "os", "os_lvgl")]
  [string]$Target = "all"
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
Push-Location $Root
try {
  $Cli  = Join-Path $Root ".tools\arduino-cli.exe"
  $Cfg  = Join-Path $Root ".tools\arduino-cli.yaml"
  $Libs = Join-Path $Root "libs"
  $Fqbn = "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,FlashMode=qio"

  if (-not (Test-Path $Cli)) {
    throw "arduino-cli no encontrado en $Cli"
  }

  # Ensure arduino-cli.yaml always points cleanly to this project's .tools
  $yamlContent = @"
board_manager:
  additional_urls:
    - https://espressif.github.io/arduino-esp32/package_esp32_index.json
directories:
  data: $($Root)\.tools\data
  downloads: $($Root)\.tools\staging
  user: $($Root)\.tools\user
"@
  Set-Content -Path $Cfg -Value $yamlContent -Encoding UTF8

  # Sync single-source config files ONLY if changed (preserves LVGL object cache for fast incremental builds!)
  function Sync-IfChanged($src, $dst) {
    if (-not (Test-Path $dst) -or ((Get-FileHash $src).Hash -ne (Get-FileHash $dst).Hash)) {
      Copy-Item $src $dst -Force
    }
  }
  Sync-IfChanged "config\partitions_16mb.csv" "firmware\bootloader\partitions.csv"
  Sync-IfChanged "config\partitions_16mb.csv" "firmware\os_c\partitions.csv"
  Sync-IfChanged "config\partitions_16mb.csv" "firmware\os\partitions.csv"
  Sync-IfChanged "config\lv_conf.h" ".tools\user\libraries\lv_conf.h"

  if ($Target -eq "all" -or $Target -eq "bootloader") {
    Write-Host "`n=== [1/2] Compilando Mini-Bootloader (factory @ 0x10000, 2MB) ===" -ForegroundColor Cyan
    New-Item -ItemType Directory -Force -Path "build\bootloader" | Out-Null
    & $Cli compile --fqbn $Fqbn --config-file $Cfg --libraries $Libs `
      --build-property "upload.maximum_size=2097152" `
      --build-path (Join-Path $env:TEMP "nmetro_boot_build") `
      --output-dir "build\bootloader" `
      "firmware\bootloader"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
  }

  if ($Target -eq "all" -or $Target -eq "os") {
    Write-Host "`n=== [2/2] Compilando MetroSlashOS v3.0 PURE-C (0% LVGL, -O2, ota_0 @ 0x210000) ===" -ForegroundColor Cyan
    New-Item -ItemType Directory -Force -Path "build\os" | Out-Null
    & $Cli compile --fqbn $Fqbn --config-file $Cfg --libraries $Libs `
      --build-property "upload.maximum_size=6291456" `
      --build-property "compiler.optimization_flags=-O2" `
      --build-path (Join-Path $env:TEMP "nmetro_osc_build") `
      --output-dir "build\os" `
      "firmware\os_c"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    # Export under canonical os.ino.* names so flash.ps1 and GitHub OTA stay 100% compatible!
    Copy-Item "build\os\os_c.ino.bin"            "build\os\os.ino.bin"            -Force
    Copy-Item "build\os\os_c.ino.bootloader.bin" "build\os\os.ino.bootloader.bin" -Force
    Copy-Item "build\os\os_c.ino.partitions.bin" "build\os\os.ino.partitions.bin" -Force

    New-Item -ItemType Directory -Force -Path "sdcard\os" | Out-Null
    Copy-Item "build\os\os.ino.bin" "sdcard\os\metroslash_os.bin" -Force
    Copy-Item "build\os\os.ino.bin" "sdcard\os\nothing_metro.bin" -Force
    Write-Host "`n[OK] Imágenes Pure-C exportadas: sdcard\os\metroslash_os.bin + nothing_metro.bin" -ForegroundColor Green
  }

  if ($Target -eq "os_lvgl") {
    Write-Host "`n=== Compilando MetroSlashOS Legacy LVGL ===" -ForegroundColor Yellow
    New-Item -ItemType Directory -Force -Path "build\os" | Out-Null
    & $Cli compile --fqbn $Fqbn --config-file $Cfg --libraries $Libs `
      --build-property "upload.maximum_size=6291456" `
      --build-property "compiler.optimization_flags=-O2" `
      --build-path (Join-Path $env:TEMP "nmetro_os_build") `
      --output-dir "build\os" `
      "firmware\os"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
  }

  Write-Host "`n=== COMPILACIÓN COMPLETADA SIN ERRORES ===" -ForegroundColor Green
} finally {
  Pop-Location
}
