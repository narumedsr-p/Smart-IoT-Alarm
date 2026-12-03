#!/usr/bin/env bash
# Build the STM32 firmware. Uses arm-none-eabi-gcc from PATH if present,
# otherwise falls back to the toolchain bundled with STM32CubeIDE.
set -e
cd "$(dirname "$0")"

if ! command -v arm-none-eabi-gcc >/dev/null 2>&1; then
    CUBE_TC=$(find /Applications/STM32CubeIDE.app -type d -name bin \
        -path '*gnu-tools-for-stm32*' 2>/dev/null | head -1)
    [ -n "$CUBE_TC" ] && export PATH="$CUBE_TC:$PATH"
fi
command -v arm-none-eabi-gcc >/dev/null 2>&1 || {
    echo "arm-none-eabi-gcc not found. Install 'brew install --cask gcc-arm-embedded' or STM32CubeIDE." >&2
    exit 1
}

PRESET=${1:-Debug}
cmake --preset "$PRESET"
cmake --build "build/$PRESET"
echo "Artifacts in build/$PRESET/: smart_alarm_f411re.{elf,hex,bin}"
