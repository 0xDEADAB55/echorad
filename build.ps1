# Portable build wrapper for ECHORAD.
#
# Keeps every PlatformIO package (platform, toolchain, framework,
# libraries) inside the project's .pio-home directory instead of the
# global ~/.platformio home, so the project builds without any
# board support installed directly in PlatformIO.
#
# Usage: .\build.ps1 [pio run args]   e.g. .\build.ps1 -t clean

$ErrorActionPreference = "Stop"

$env:PLATFORMIO_CORE_DIR = Join-Path $PSScriptRoot ".pio-home"
Write-Host "PlatformIO core dir: $env:PLATFORMIO_CORE_DIR"

$pio = Get-Command pio -ErrorAction SilentlyContinue
if (-not $pio) {
    $fallback = Join-Path $env:USERPROFILE ".platformio\penv\Scripts\pio.exe"
    if (Test-Path $fallback) {
        $pio = $fallback
    }
}
if (-not $pio) {
    Write-Error "PlatformIO not found. Install it first: https://docs.platformio.org/en/latest/core_installation.html"
    exit 1
}

& $pio run @args
exit $LASTEXITCODE
