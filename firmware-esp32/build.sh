#!/usr/bin/env bash
# Compile (and optionally flash) the ESP32-S3 bridge firmware.
#   ./build.sh            compile only
#   ./build.sh /dev/tty.* compile then upload to that serial port
set -e
cd "$(dirname "$0")"
SKETCH=smart_alarm_esp32
FQBN=esp32:esp32:esp32s3

command -v arduino-cli >/dev/null || { echo "install: brew install arduino-cli" >&2; exit 1; }
[ -f "$SKETCH/secrets.h" ] || { cp "$SKETCH/secrets.h.example" "$SKETCH/secrets.h";
    echo "Created $SKETCH/secrets.h from the example — fill in Wi-Fi + NETPIE before flashing."; }

arduino-cli compile -b "$FQBN" "$SKETCH"
[ -n "$1" ] && arduino-cli upload -b "$FQBN" -p "$1" "$SKETCH"
