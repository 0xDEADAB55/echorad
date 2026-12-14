#!/usr/bin/env bash
# Portable build wrapper for ECHORAD.
#
# Keeps every PlatformIO package (platform, toolchain, framework,
# libraries) inside the project's .pio-home directory instead of the
# global ~/.platformio home, so the project builds without any
# board support installed directly in PlatformIO.
#
# Usage: ./build.sh [pio run args]   e.g. ./build.sh -t clean

set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export PLATFORMIO_CORE_DIR="$root/.pio-home"
echo "PlatformIO core dir: $PLATFORMIO_CORE_DIR"

if command -v pio >/dev/null 2>&1; then
    exec pio run "$@"
fi

fallback="$HOME/.platformio/penv/bin/pio"
if [ -x "$fallback" ]; then
    exec "$fallback" run "$@"
fi

echo "PlatformIO not found. Install it first: https://docs.platformio.org/en/latest/core_installation.html" >&2
exit 1
