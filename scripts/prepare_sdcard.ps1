<#
.SYNOPSIS
  Prepara una tarjeta MicroSD en MBR + FAT32 y copia los archivos de Nothing-Metro OS.

.DESCRIPTION
  Windows bloquea el formato FAT32 en tarjetas mayores a 32 GB (como 64 GB, 128 GB o 256 GB),
  obligando a usar NTFS o exFAT, los cuales NO son compatibles con el driver SD (FatFs) del ESP32-S3.

  Este script:
    1. Verifica que la unidad indicada sea realmente un disco extraíble / USB (nunca toca C: ni discos internos).
    2. Pide confirmación explícita antes de borrar datos.
    3. Crea una partición MBR + FAT32 de 32 GB (máxima compatibilidad y arranque ultra rápido en ESP32-S3)
       usando diskpart nativo de Windows (sin programas externos).
    4. Copia sdcard\os\nothing_metro.bin y sdcard\themes\custom.json a la raíz de la MicroSD
       y verifica el hash SHA256.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File .\scripts\prepare_sdcard.ps1 -DriveLetter D

.EXAMPLE
  # Solo copiar archivos si la MicroSD ya está en FAT32:
  powershell -ExecutionPolicy Bypass -File .\scripts\prepare_sdcard.ps1 -DriveLetter D -CopyOnly
#>
param(
  [string]$DriveLetter = "",
  [int]$PartitionSizeMB = 30720, # 30 GB FAT32 (máxima velocidad y compatibilidad en ESP32-S3)
  [switch]$CopyOnly,
  [switch]$Force
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$SdSrcDir = Join-Path $Root "sdcard"
$OsBinSrc = Join-Path $SdSrcDir "os\nothing_metro.bin"

if (-not (Test-Path $OsBinSrc)) {
  $BuildBin = Join-Path $Root "build\os\os.ino.bin"
  if (Test-Path $BuildBin) {
    New-Item -ItemType Directory -Force -Path (Join-Path $SdSrcDir "os") | Out-Null
    Copy-Item $BuildBin $OsBinSrc -Force
  } else {
    throw "No se encontró sdcard\os\nothing_metro.bin ni build\os\os.ino.bin. Ejecuta primero .\scripts\build.ps1"
  }
}

# 1. Detectar unidades extraíbles
$Removable = Get-CimInstance Win32_LogicalDisk | Where-Object { $_.DriveType -eq 2 }
if (-not $Removable) {
  throw "No se detectó ninguna tarjeta MicroSD / unidad extraíble conectada."
}

Write-Host "`n=== Unidades extraíbles detectadas ===" -ForegroundColor Cyan
$Removable | Select-Object DeviceID, VolumeName, FileSystem,
  @{N='TotalGB';E={[math]::Round($_.Size/1GB,2)}},
  @{N='LibreGB';E={[math]::Round($_.FreeSpace/1GB,2)}} | Format-Table -AutoSize

if (-not $DriveLetter) {
  if (@($Removable).Count -eq 1) {
    $DriveLetter = $Removable.DeviceID.TrimEnd(':')
    Write-Host "Unidad seleccionada automáticamente: $($DriveLetter):" -ForegroundColor Yellow
  } else {
    $DriveLetter = (Read-Host "Escribe la letra de tu MicroSD (ejemplo: D)").Trim().TrimEnd(':').ToUpper()
  }
} else {
  $DriveLetter = $DriveLetter.Trim().TrimEnd(':').ToUpper()
}

if ($DriveLetter -eq "C") {
  throw "BLOQUEO DE SEGURIDAD: Nunca se permite formatear la unidad C:."
}

$TargetVol = $Removable | Where-Object { $_.DeviceID -eq "${DriveLetter}:" }
if (-not $TargetVol) {
  throw "La unidad ${DriveLetter}: no es una unidad extraíble válida."
}

# Obtener número físico de disco asociado a esa letra
$PartitionObj = Get-Partition -DriveLetter $DriveLetter -ErrorAction Stop
$DiskObj = Get-Disk -Number $PartitionObj.DiskNumber -ErrorAction Stop

if ($DiskObj.IsSystem -or $DiskObj.IsBoot -or ($DiskObj.BusType -ne "USB" -and $DiskObj.BusType -ne "SD")) {
  throw "BLOQUEO DE SEGURIDAD: El Disco $($DiskObj.Number) ($($DiskObj.FriendlyName), Bus=$($DiskObj.BusType)) no parece una MicroSD USB/SD."
}

$DiskSizeGB = [math]::Round($DiskObj.Size / 1GB, 2)
Write-Host "Objetivo verificado:" -ForegroundColor Green
Write-Host "  Letra      : ${DriveLetter}:"
Write-Host "  Disco      : Disk $($DiskObj.Number) - $($DiskObj.FriendlyName)"
Write-Host "  Capacidad  : $DiskSizeGB GB (Sistema actual: $($TargetVol.FileSystem))"

# 2. Formatear a MBR + FAT32 si no es CopyOnly
if (-not $CopyOnly) {
  # Verificar permisos de Administrador (necesarios para diskpart)
  $IsAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
  if (-not $IsAdmin) {
    Write-Host "`n[AVISO] Formatear una MicroSD >32 GB a MBR + FAT32 requiere permisos de Administrador." -ForegroundColor Yellow
    Write-Host "Abriendo PowerShell elevado (acepta el aviso de UAC)..." -ForegroundColor Yellow
    $argList = "-NoExit -ExecutionPolicy Bypass -File `"$PSCommandPath`" -DriveLetter $DriveLetter -PartitionSizeMB $PartitionSizeMB"
    if ($Force) { $argList += " -Force" }
    Start-Process powershell.exe -Verb RunAs -ArgumentList $argList
    exit 0
  }

  if (-not $Force) {
    Write-Host "`nATENCIÓN: Se borrarán TODOS los datos de ${DriveLetter}: (Disk $($DiskObj.Number) - $($DiskObj.FriendlyName), $DiskSizeGB GB)." -ForegroundColor Red
    $confirm = Read-Host "Escribe exactamente SI para formatear en MBR + FAT32 y copiar Nothing-Metro OS"
    if ($confirm -ne "SI") {
      Write-Host "Operación cancelada por el usuario." -ForegroundColor Yellow
      exit 0
    }
  }

  $DiskSizeMB = [int][math]::Floor($DiskObj.Size / 1MB)
  $UseFullDisk = ($DiskSizeMB -le 32768)

  $DpScript = @"
select disk $($DiskObj.Number)
clean
convert mbr
"@
  if ($UseFullDisk) {
    $DpScript += "`ncreate partition primary"
  } else {
    $DpScript += "`ncreate partition primary size=$PartitionSizeMB"
  }
  $DpScript += @"

format fs=fat32 quick label="NMETRO_OS"
assign letter=$DriveLetter
exit
"@

  $TmpDp = Join-Path $env:TEMP "nmetro_diskpart.txt"
  Set-Content -Path $TmpDp -Value $DpScript -Encoding ASCII

  Write-Host "`n=== Formateando Disk $($DiskObj.Number) en MBR + FAT32... ===" -ForegroundColor Cyan
  & diskpart.exe /s $TmpDp
  Remove-Item $TmpDp -Force -ErrorAction SilentlyContinue
  if ($LASTEXITCODE -ne 0) {
    throw "diskpart falló con código $LASTEXITCODE"
  }

  Start-Sleep -Seconds 2
  $VolCheck = Get-Volume -DriveLetter $DriveLetter
  if ($VolCheck.FileSystem -ne "FAT32") {
    throw "Error: la unidad ${DriveLetter}: quedó en $($VolCheck.FileSystem) en lugar de FAT32."
  }
  Write-Host "[OK] Unidad ${DriveLetter}: formateada correctamente en FAT32 ($([math]::Round($VolCheck.Size/1GB,2)) GB)." -ForegroundColor Green
} else {
  if ($TargetVol.FileSystem -ne "FAT32") {
    throw "La unidad ${DriveLetter}: está en $($TargetVol.FileSystem). El ESP32-S3 requiere FAT32 (ejecuta sin -CopyOnly para formatear)."
  }
}

# 3. Copiar todos los archivos de Nothing-Metro OS (os/, themes/, web/) a la raíz de la MicroSD
Write-Host "`n=== Copiando archivos de Nothing-Metro OS v1.5 a ${DriveLetter}:\ ===" -ForegroundColor Cyan
$DstRoot = "${DriveLetter}:\"
New-Item -ItemType Directory -Force -Path (Join-Path $DstRoot "os") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $DstRoot "themes") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $DstRoot "web\saved") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $DstRoot "web\cache") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $DstRoot "data") | Out-Null

Copy-Item (Join-Path $SdSrcDir "os\nothing_metro.bin") (Join-Path $DstRoot "os\nothing_metro.bin") -Force
if (Test-Path (Join-Path $SdSrcDir "themes\custom.json")) {
  Copy-Item (Join-Path $SdSrcDir "themes\custom.json") (Join-Path $DstRoot "themes\custom.json") -Force
}
if (Test-Path (Join-Path $SdSrcDir "web")) {
  Copy-Item (Join-Path $SdSrcDir "web\*") (Join-Path $DstRoot "web\") -Recurse -Force
}

# 4. Verificar integridad SHA256
$HashSrc = (Get-FileHash (Join-Path $SdSrcDir "os\nothing_metro.bin") -Algorithm SHA256).Hash
$HashDst = (Get-FileHash (Join-Path $DstRoot "os\nothing_metro.bin") -Algorithm SHA256).Hash
if ($HashSrc -ne $HashDst) {
  throw "ERROR DE INTEGRIDAD: el hash SHA256 no coincide tras copiar a la MicroSD."
}

$BinKB = [math]::Round((Get-Item (Join-Path $DstRoot "os\nothing_metro.bin")).Length / 1KB, 1)
Write-Host "[OK] Copiado y verificado por SHA256:" -ForegroundColor Green
Write-Host "  ${DriveLetter}:\os\nothing_metro.bin ($BinKB KB)"
Write-Host "  ${DriveLetter}:\themes\custom.json"
Write-Host "  SHA256: $HashDst"
Write-Host "`n¡Listo! Ya puedes expulsar la MicroSD de forma segura e insertarla en tu Waveshare ESP32-S3-Touch-LCD-7." -ForegroundColor Green
