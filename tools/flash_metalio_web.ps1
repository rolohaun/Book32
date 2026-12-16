# Writes the web interface's files (data/) to the Metalio E-INK4 Plus.
#
# They live in their own 1 MB LittleFS partition ("spiffs", at 0x810000), which
# flashing the firmware does not touch. Do NOT use "build_metalio.ps1 -Target
# buildfs" / "uploadfs" for this: PlatformIO sizes that image for the ebooks
# partition (7 MB), and written at 0x810000 it breaks the web page and runs
# over the internal book storage behind it. This builds a 1 MB image and
# refuses to write anything else.
#
#   & .\tools\flash_metalio_web.ps1 -Port COM8
param(
    [Parameter(Mandatory = $true)][string]$Port,
    [string]$Env = "metalio_eink4_plus",
    [string]$CoreDir = "$env:USERPROFILE\.platformio-s31",
    # mklittlefs comes with the release toolchain (the other boards'), not the S31 one.
    [string]$MkLittleFs = "$env:USERPROFILE\.platformio\packages\tool-mklittlefs\mklittlefs.exe"
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
$offset = "0x810000"
$size = 0x100000  # the "spiffs" partition in partitions_16MB_lilygo.csv
$image = Join-Path $root ".pio\build-s31\$Env\web_1mb.bin"
$esptool = Join-Path $CoreDir "packages\tool-esptoolpy\esptool.py"
$toolPython = Join-Path $CoreDir "penv\Scripts\python.exe"
if (-not (Test-Path $MkLittleFs)) { throw "mklittlefs not found at $MkLittleFs (build another board once to install it)." }
if (-not (Test-Path $esptool) -or -not (Test-Path $toolPython)) {
    throw "esptool or its Python not found under $CoreDir (run build_metalio.ps1 -Target upload once to install them)."
}
New-Item -ItemType Directory -Force (Split-Path $image -Parent) | Out-Null
& $MkLittleFs -c (Join-Path $root "data") -s $size -p 256 -b 4096 $image | Out-Null
if ($LASTEXITCODE -ne 0) { throw "mklittlefs failed (do the files in data/ still fit in 1 MB?)." }
if ((Get-Item $image).Length -ne $size) { throw "The web image is $((Get-Item $image).Length) bytes, not ${size}: not written." }
# esptool writes progress to stderr, which Windows PowerShell 5.1 turns into
# errors under "Stop"; its exit code is what decides.
$ErrorActionPreference = "Continue"
$env:PYTHONIOENCODING = "utf-8"
& $toolPython $esptool --chip esp32s31 --port $Port --baud 921600 --before default-reset --after hard-reset write-flash $offset $image
exit $LASTEXITCODE
