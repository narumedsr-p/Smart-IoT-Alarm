# Smart IoT Alarm

Wake-up alarm where the clock (NUCLEO-F411RE + ESP32) is the source of truth and
a cloud dashboard is just a remote. Dismiss by waving a hand over an HC-SR04
sensor N times; the alarm sound is a KY-006 buzzer.

**State:** firmware (STM32 + ESP32) and the shared protocol all compile; the
pure-C logic is host-tested. **Nothing is verified on real hardware yet.** Full
design: [`smart_alarm_design.pdf`](smart_alarm_design.pdf). Task list:
[`docs/status.md`](docs/status.md).

## Prerequisites (install only what you'll touch)

| To... | Install |
|---|---|
| Run dashboard / server / simulator, run server tests | **Node 22+** |
| Run host logic tests (protocol, wave FSM, alarm mgr) | a C compiler — `clang`/`gcc` (macOS: Xcode Command Line Tools) |
| Build STM32 firmware | `arm-none-eabi-gcc` (from STM32CubeIDE, or `brew install --cask gcc-arm-embedded`) + `cmake` + `ninja` |
| Flash STM32 | nothing (drag-drop `.bin`), or `brew install stlink` for `st-flash` |
| Build ESP32 firmware | `brew install arduino-cli` → `arduino-cli core install esp32:esp32` → `arduino-cli lib install ArduinoJson` |
| Rebuild the design PDF (optional) | a LaTeX install (`latexmk`) |

## Build & test

```bash
./tests/run.sh                              # host logic tests, no toolchain
cd server && npm test && node server.js     # proxy + dashboard at :8787
node server/simulate-esp32.js               # fake device (until real HW)

./firmware-stm32/build.sh                   # -> firmware-stm32/build/Debug/*.bin
#   flash: drop the .bin on the NODE_F411RE USB drive, or:
#   st-flash write firmware-stm32/build/Debug/smart_alarm_f411re.bin 0x08000000

cp firmware-esp32/smart_alarm_esp32/secrets.h.example \
   firmware-esp32/smart_alarm_esp32/secrets.h     # fill Wi-Fi + NETPIE
./firmware-esp32/build.sh [/dev/cu.usbmodem1101]      # compile [+ upload]
```

Credentials: copy `server/.env.example` → `server/.env` (NETPIE id/token) for the
server/simulator; fill `secrets.h` (git-ignored) for the ESP32. Never run the
ESP32 and `simulate-esp32.js` at once — same device identity.

## Layout

```
dashboard/        Web UI (talks only to server/, never NETPIE directly)
server/           NETPIE proxy + static server + ESP32 simulator
protocol/         Shared UART frame codec (used by both firmwares)
firmware-stm32/   STM32F411 app: wave FSM, alarm mgr, DS1302, HC-SR04, buzzer
firmware-esp32/   ESP32 Wi-Fi/NTP/NETPIE↔UART bridge
tests/            Host unit tests (no board needed)
docs/             protocol.md, wiring.md, status.md
hardware/         BOM.md
```

## Hardware

Two boards (NUCLEO-F411RE + YD-ESP32-S3), all 3.3 V **except the HC-SR04** (VCC
5 V; its 5 V Echo wires direct to PA8, which is 5V-tolerant). Per-wire table:
[`docs/wiring.md`](docs/wiring.md).
Parts: [`hardware/BOM.md`](hardware/BOM.md).
