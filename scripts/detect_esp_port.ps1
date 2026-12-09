param(
  [switch]$List,
  [switch]$Quiet,
  [switch]$Interactive,
  [int]$WaitSeconds = 0
)

$ErrorActionPreference = 'Stop'

function Get-EspUsbPorts {
  $all = Get-CimInstance Win32_PnPEntity -ErrorAction SilentlyContinue | Where-Object {
    $_.Name -match '\(COM\d+\)' -and
    $_.PNPDeviceID -notmatch '^BTHENUM\\' -and
    $_.Name -notmatch 'Bluetooth'
  }

  $found = @()
  foreach ($d in $all) {
    if ($d.Name -match '\((COM\d+)\)') {
      $port = $Matches[1]
      $id = [string]$d.PNPDeviceID
      $priority = 90
      $kind = "USB Serial"

      if ($id -match 'VID_303A') {
        $priority = 1
        $kind = "ESP32-S3 USB Nativo (JTAG/CDC)"
      } elseif ($id -match 'VID_1A86') {
        $priority = 2
        $kind = "WCH CH343/CH340 UART"
      } elseif ($id -match 'VID_10C4') {
        $priority = 3
        $kind = "Silicon Labs CP210x UART"
      } elseif ($id -match 'VID_0403') {
        $priority = 4
        $kind = "FTDI USB-UART"
      } elseif ($id -match '^USB\\') {
        $priority = 10
        $kind = "Dispositivo Serie USB"
      } else {
        continue
      }

      $found += [PSCustomObject]@{
        Port     = $port
        Kind     = $kind
        Priority = $priority
        Name     = $d.Name
        DeviceId = $id
      }
    }
  }

  # Also cross-check active SerialPort list so ghost/stale ports are excluded
  $liveNames = [System.IO.Ports.SerialPort]::GetPortNames()
  $found = $found | Where-Object { $liveNames -contains $_.Port } | Sort-Object Priority, Port -Unique
  return @($found)
}

$ports = Get-EspUsbPorts

if ($ports.Count -eq 0 -and $WaitSeconds -gt 0) {
  if (-not $Quiet) {
    Write-Host "[USB] Esperando ESP32-S3 por USB (hasta ${WaitSeconds}s, conecta el cable o presiona Ctrl+C)..." -ForegroundColor Yellow
  }
  $deadline = (Get-Date).AddSeconds($WaitSeconds)
  while ((Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 500
    $ports = Get-EspUsbPorts
    if ($ports.Count -gt 0) { break }
  }
}

if ($List) {
  if ($ports.Count -eq 0) {
    Write-Host "  (Ningun ESP32-S3 / puente USB-UART detectado; puertos Bluetooth omitidos)" -ForegroundColor Yellow
  } else {
    $i = 1
    foreach ($p in $ports) {
      Write-Host ("  [{0}] {1,-5} -> {2}  ({3})" -f $i, $p.Port, $p.Kind, $p.Name) -ForegroundColor Green
      $i++
    }
  }
  exit 0
}

if ($ports.Count -eq 0) {
  if (-not $Quiet) {
    Write-Error "No se detecto ninguna placa ESP32-S3 conectada por USB."
  }
  exit 1
}

$selected = $ports[0]
if ($Interactive -and $ports.Count -gt 1) {
  Write-Host "`nSe detectaron multiples puertos USB compatibles:" -ForegroundColor Cyan
  $i = 1
  foreach ($p in $ports) {
    Write-Host ("  [{0}] {1,-5} -> {2}" -f $i, $p.Port, $p.Kind) -ForegroundColor White
    $i++
  }
  $pick = Read-Host "Elige puerto [Enter = 1 ($($ports[0].Port))]"
  if ($pick -match '^\d+$') {
    $idx = [int]$pick - 1
    if ($idx -ge 0 -and $idx -lt $ports.Count) {
      $selected = $ports[$idx]
    }
  }
}

if ($Quiet) {
  Write-Output $selected.Port
} else {
  Write-Output "$($selected.Port)|$($selected.Kind)"
}
exit 0
