# Fast build-and-flash for the Metalio E-INK4 Plus while developing.
#
# "build_metalio.ps1 -Target upload" runs PlatformIO twice over (build, then its
# upload pass), and each pass spends over a minute on start-up and dependency
# checks before doing anything: about 3 minutes in all. This builds once and then
# writes only the application image with esptool directly: about 2 minutes, of
# which the write itself is ~35 s. With -NoBuild it only flashes the last build.
#
# The bootloader and partition table are not rewritten. After changing those (or
# the platform version, or on a blank board), use build_metalio.ps1 -Target upload.
#
#   & .\tools\flash_metalio.ps1 -Port COM8
#   & .\tools\flash_metalio.ps1 -Port COM8 -NoBuild
param(
    [Parameter(Mandatory = $true)][string]$Port,
    [switch]$NoBuild,
    [string]$Env = "metalio_eink4_plus",
    [string]$CoreDir = "$env:USERPROFILE\.platformio-s31",
    [string]$Python = "$env:USERPROFILE\Downloads\Dev\pio62-venv\Scripts\python.exe"
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
if (-not $NoBuild) {
    & (Join-Path $PSScriptRoot "build_metalio.ps1") -CoreDir $CoreDir -Python $Python -Env $Env
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
$image = Join-Path $root ".pio\build-s31\$Env\firmware.bin"
if (-not (Test-Path $image)) { throw "No build at $image. Run without -NoBuild first." }
$esptool = Join-Path $CoreDir "packages\tool-esptoolpy\esptool.py"
# The platform's own Python environment: it has esptool's modules; the PlatformIO venv does not.
$toolPython = Join-Path $CoreDir "penv\Scripts\python.exe"
if (-not (Test-Path $esptool) -or -not (Test-Path $toolPython)) {
    throw "esptool or its Python not found under $CoreDir (run build_metalio.ps1 -Target upload once to install them)."
}
# esptool writes progress to stderr, which Windows PowerShell 5.1 turns into
# errors under "Stop"; its exit code is what decides.
$ErrorActionPreference = "Continue"
& $toolPython $esptool --chip esp32s31 --port $Port --baud 921600 --before default-reset --after hard-reset write-flash -z 0x10000 $image
exit $LASTEXITCODE
