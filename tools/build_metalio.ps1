# Builds (or uploads) the Metalio E-INK4 Plus env.
#
# The ESP32-S31 needs the pre-release pioarduino platform (Arduino 4.0 /
# ESP-IDF 6.1) and PlatformIO Core 6.2+. Both live apart from the release
# toolchain: installing that platform into ~/.platformio replaces shared
# packages (Arduino framework, esptool, scons) the other boards depend on.
# Run from PowerShell: ESP-IDF's tool installer refuses Git Bash / MSYS.
#
#   & .\tools\build_metalio.ps1                 # firmware
#   & .\tools\build_metalio.ps1 -Target buildfs # LittleFS image
#   & .\tools\build_metalio.ps1 -Target upload -Port COM7
#   & .\tools\build_metalio.ps1 -Target uploadfs -Port COM7
param(
    [string]$Target = "",
    [string]$Port = "",
    [string]$Env = "metalio_eink4_plus",
    [string]$CoreDir = "$env:USERPROFILE\.platformio-s31",
    [string]$Python = "$env:USERPROFILE\Downloads\Dev\pio62-venv\Scripts\python.exe"
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Python)) {
    throw "PlatformIO 6.2 venv not found at $Python. Create it with: python -m venv <dir>; <dir>\Scripts\python.exe -m pip install platformio==6.2.0"
}
$env:PLATFORMIO_CORE_DIR = $CoreDir
Set-Location (Split-Path $PSScriptRoot -Parent)
# Its own build folder: PlatformIO 6.1 (the other boards) and 6.2 each wipe a
# build folder the other one used last.
$env:PLATFORMIO_BUILD_DIR = Join-Path (Get-Location) ".pio\build-s31"
$pioArgs = @("-m", "platformio", "run", "-e", $Env)
if ($Target) { $pioArgs += @("-t", $Target) }
if ($Port) { $pioArgs += @("--upload-port", $Port) }
# Compiler warnings arrive on stderr, which Windows PowerShell 5.1 turns into
# errors under "Stop"; the build's exit code is what decides.
$ErrorActionPreference = "Continue"
& $Python @pioArgs 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
