param(
  [string]$Port = "COM13",
  [string]$DataDir = (Join-Path $PSScriptRoot "..\opencode_usage\data"),
  [string]$Offset = "0x210000",
  [string]$Size = "0x1E0000"
)

$ErrorActionPreference = "Stop"

function Find-Esptool {
  $root = Join-Path $env:LOCALAPPDATA "Arduino15\packages\esp32\tools"
  $esptool = Get-ChildItem -Path $root -Recurse -Filter "esptool.exe" -ErrorAction SilentlyContinue |
    Where-Object { $_.FullName -match "esptool_py" } |
    Sort-Object FullName -Descending |
    Select-Object -First 1
  if (-not $esptool) { throw "esptool.exe not found under $root" }
  return $esptool.FullName
}

function Find-Mklittlefs {
  $root = Join-Path $env:LOCALAPPDATA "Arduino15\packages\esp32\tools\mklittlefs"
  $exe = Get-ChildItem -Path $root -Recurse -Filter "mklittlefs.exe" -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending |
    Select-Object -First 1
  if (-not $exe) { throw "mklittlefs.exe not found under $root" }
  return $exe.FullName
}

if (-not (Test-Path $DataDir)) { throw "DataDir not found: $DataDir" }

$mklittlefs = Find-Mklittlefs
$esptool = Find-Esptool
$sizeBytes = [Convert]::ToInt64($Size, 16)
$image = Join-Path $env:TEMP "littlefs-config.bin"

Write-Host "== Step 1/3: build LittleFS image (size $sizeBytes bytes) =="
Write-Host "  mklittlefs: $mklittlefs"
& $mklittlefs -c $DataDir -b 4096 -p 256 -s $sizeBytes $image
if ($LASTEXITCODE -ne 0) { throw "mklittlefs failed (exit $LASTEXITCODE)" }
Write-Host "  image: $image"

Write-Host "== Step 2/3: erase spiffs partition ($Offset, $Size) =="
Write-Host "  esptool: $esptool"
& $esptool --chip esp32 --port $Port --baud 921600 erase_region $Offset $Size
if ($LASTEXITCODE -ne 0) { throw "erase_region failed (exit $LASTEXITCODE)" }

Write-Host "== Step 3/3: write LittleFS image at $Offset =="
& $esptool --chip esp32 --port $Port --baud 921600 write_flash $Offset $image
if ($LASTEXITCODE -ne 0) { throw "write_flash failed (exit $LASTEXITCODE)" }

Write-Host ""
Write-Host "Done. Config files flashed to LittleFS (offset $Offset)."
