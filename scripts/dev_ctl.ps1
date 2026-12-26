param(
  [string]$Port = "",
  [string]$Ip = "",
  [ValidateSet("stat", "screenshot", "nav", "cmd", "token")]
  [string]$Action = "stat",
  [string]$Arg = "home",
  [string]$Out = "screenshot.bmp",
  [string]$Token = ""
)

$ErrorActionPreference = 'Stop'

function Save-BmpOrPng([byte[]]$Bytes, [string]$OutPath) {
  if ($OutPath.ToLower().EndsWith(".png")) {
    Add-Type -AssemblyName System.Drawing
    $ms = New-Object System.IO.MemoryStream (,$Bytes)
    try {
      $bmp = [System.Drawing.Bitmap]::FromStream($ms)
      try {
        $bmp.Save($OutPath, [System.Drawing.Imaging.ImageFormat]::Png)
      } finally {
        $bmp.Dispose()
      }
    } finally {
      $ms.Dispose()
    }
  } else {
    [IO.File]::WriteAllBytes($OutPath, $Bytes)
  }
}

if ($Ip) {
  # Wi-Fi endpoints require the per-device API token (X-Metro-Token / ?token=).
  # Get it once over USB serial:  .\dev_ctl.ps1 -Action token
  # or set it via env:  $env:METROSLASH_TOKEN = "<token>"
  if (-not $Token) { $Token = $env:METROSLASH_TOKEN }
  $hdr = @{}
  if ($Token) { $hdr['X-Metro-Token'] = $Token }
  try {
    if ($Action -eq "stat") {
      (Invoke-WebRequest -Uri "http://$Ip/api/telemetry" -Headers $hdr -UseBasicParsing -TimeoutSec 8).Content
    } elseif ($Action -eq "screenshot") {
      $uri = "http://$Ip/api/screenshot.bmp"
      if ($Token) { $uri += "?token=$([Uri]::EscapeDataString($Token))" }
      $resp = Invoke-WebRequest -Uri $uri -UseBasicParsing -TimeoutSec 15
      Save-BmpOrPng -Bytes $resp.Content -OutPath $Out
      Write-Host "[OK] Screenshot saved to $Out ($((Get-Item $Out).Length) bytes)" -ForegroundColor Green
    } elseif ($Action -eq "nav") {
      $enc = [Uri]::EscapeDataString("NAV $Arg")
      (Invoke-WebRequest -Uri "http://$Ip/api/dev?cmd=$enc" -Headers $hdr -Method Post -UseBasicParsing -TimeoutSec 8).Content
    } elseif ($Action -eq "cmd") {
      $enc = [Uri]::EscapeDataString($Arg)
      (Invoke-WebRequest -Uri "http://$Ip/api/dev?cmd=$enc" -Headers $hdr -Method Post -UseBasicParsing -TimeoutSec 8).Content
    }
    exit 0
  } catch {
    if ("$($_.Exception.Message)" -match "401|Unauthorized") {
      throw "401 Unauthorized: pass -Token <API_TOKEN> (read it with '-Action token' over USB serial) or set `$env:METROSLASH_TOKEN"
    }
    throw
  }
}

if (-not $Port -or $Port -ieq "AUTO" -or ([System.IO.Ports.SerialPort]::GetPortNames() -notcontains $Port)) {
  $detectScript = Join-Path $PSScriptRoot "detect_esp_port.ps1"
  if (Test-Path $detectScript) {
    $autoPort = & $detectScript -Quiet
    if ($LASTEXITCODE -eq 0 -and $autoPort) {
      $Port = ($autoPort | Select-Object -Last 1).Trim()
    }
  }
  if (-not $Port -or $Port -ieq "AUTO") {
    throw "No se detecto puerto USB de ESP32-S3 (conecta USB o usa -Ip <ESP32_IP>)"
  }
}

$sp = New-Object System.IO.Ports.SerialPort $Port, 115200, 'None', 8, 'One'
$sp.DtrEnable = $false
$sp.RtsEnable = $false
$sp.ReadTimeout = 5000
if ($Action -eq "screenshot") { $sp.ReadBufferSize = 131072 }
$sp.Open()
try {
  Start-Sleep -Milliseconds 150
  $null = $sp.ReadExisting()
  if ($Action -eq "stat") {
    $sp.WriteLine("DEV:STAT")
    Start-Sleep -Milliseconds 350
    Write-Host $sp.ReadExisting()
  } elseif ($Action -eq "token") {
    $sp.WriteLine("DEV:TOKEN")
    Start-Sleep -Milliseconds 350
    $raw = $sp.ReadExisting()
    if ($raw -match 'DEV:RESP\s+(\S+)') { Write-Host $Matches[1] } else { Write-Host $raw }
  } elseif ($Action -eq "nav") {
    $sp.WriteLine("DEV:NAV $Arg")
    Start-Sleep -Milliseconds 300
    Write-Host $sp.ReadExisting()
  } elseif ($Action -eq "cmd") {
    $sp.WriteLine("DEV:$Arg")
    Start-Sleep -Milliseconds 400
    Write-Host $sp.ReadExisting()
  } elseif ($Action -eq "screenshot") {
    $sp.WriteLine("DEV:SCREEN")
    $len = 0
    for ($tries = 0; $tries -lt 40; $tries++) {
      $lineBytes = New-Object System.Collections.Generic.List[byte]
      while ($true) {
        $b = $sp.ReadByte()
        if ($b -eq 10) { break }
        if ($b -ne 13) { $lineBytes.Add([byte]$b) }
      }
      $header = [System.Text.Encoding]::ASCII.GetString($lineBytes.ToArray()).Trim()
      if ($header -match "<<BMP_BEGIN:(\d+)>>") {
        $len = [int]$Matches[1]
        break
      }
    }
    if ($len -le 0) { throw "Timeout waiting for <<BMP_BEGIN>> marker" }
    $buf = New-Object byte[] $len
    $read = 0
    while ($read -lt $len) {
      $n = $sp.Read($buf, $read, [Math]::Min(4096, $len - $read))
      if ($n -le 0) { break }
      $read += $n
    }
    Save-BmpOrPng -Bytes $buf -OutPath $Out
    Write-Host "[OK] Serial screenshot saved to $Out ($read / $len bytes)" -ForegroundColor Green
  }
} finally {
  $sp.Close()
}
