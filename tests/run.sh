#!/usr/bin/env bash
# Host unit tests for the pure-C firmware logic (no ARM toolchain needed).
set -e
cd "$(dirname "$0")/.."
CC=${CC:-cc}
CFLAGS="-std=c11 -Wall -Wextra -Werror -O1 -g"
P=protocol
A=firmware-stm32/App
OUT=$(mktemp -d)

$CC $CFLAGS -I$P tests/test_link.c $P/link_protocol.c -o "$OUT/test_link"
$CC $CFLAGS -I$A tests/test_wave.c $A/wave_detector.c -o "$OUT/test_wave"
$CC $CFLAGS -I$A tests/test_alarm.c $A/alarm_manager.c \
    tests/fake_ds1302.c tests/fake_melody.c -o "$OUT/test_alarm"

rc=0
"$OUT/test_link"  || rc=1
"$OUT/test_wave"  || rc=1
"$OUT/test_alarm" || rc=1
rm -rf "$OUT"
exit $rc
