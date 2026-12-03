# Task status

Task IDs and ownership (M1–M4) match `smart_alarm_design.pdf` §3 (Team Roles
and Work Breakdown). This file only tracks done vs. not-started; it does not
duplicate the estimates/dependencies table — see the PDF for those.

## Phase 0 — Foundations

- [x] T0.1 — UART protocol + cloud schema + module headers frozen (`docs/protocol.md`)
- [x] T0.2 — Repo + folder skeleton
- [~] T0.3 — F411RE CubeMX `.ioc` done; pin map + wiring (`docs/wiring.md`) + BOM (`hardware/BOM.md`) done. Caveat: `.ioc` still lists PB0 as the old IR input — the HC-SR04 driver reconfigures PB0/PA8 itself at runtime, so this is harmless; sync it in CubeMX if you regenerate

## M1 — Cloud & Dashboard (owner: M1)

- [x] T1.1 — Cloud project, credentials, shadow rules
- [x] T1.2 — Dashboard UI (alarm list, status card, test ring)
- [x] T1.3 — Dashboard ↔ NETPIE shadow, confirmed/not-confirmed state
- [ ] T1.4 — Cloud ↔ ESP32 end-to-end test (blocked on T2.4 — no ESP32 firmware yet; `server/simulate-esp32.js` substitutes for now)

## M2 — ESP32 & Link (owner: M2)

- [~] T2.1 — ESP32 Wi-Fi + NTP → `$TIM` (`firmware-esp32/smart_alarm_esp32.ino`); compiles, untested on hardware
- [x] T2.2 — `protocol/link_protocol.[ch]`: framing + XOR checksum + byte-feed parser, host-tested (`tests/test_link.c`); ACK/retry now in the ESP32 `stmCommand()` (3× / 200 ms)
- [~] T2.3 — NETPIE shadow client (REST GET/PUT) on ESP32; compiles, untested
- [~] T2.4 — Bridge: per-slot diff → `ALM`/`CAN`, boot resync (one-shot-overdue exception), `TST`/`CAN,T`, and `STA/EVT/WAV/ACK` → reported; compiles, untested
- [x] T2.5 — `TIM`/`ALM`/`CAN`/`CLR`/`TST`/`PNG` handlers + `ACK`/`NAK`/`STA`/`EVT`/`WAV` on STM32 (`App/app.c`); firmware compiles (`firmware-stm32/build.sh`)

## M3 — Logic & Sensors (owner: M3)

- [x] T3.1 — Wave FSM host-tested (`App/wave_detector.[ch]`, `tests/test_wave.c`) + HC-SR04 driver (`App/hcsr04.c`, Trig PB0 / Echo PA8) wired in `App/app.c` superloop (hand within 20 cm = present)
- [x] T3.2 — Alarm manager (4 slots, weekday mask, once-per-day, collision/skip, one-shot self-disarm, DS1302-RAM persistence); host-tested (`App/alarm_manager.[ch]`, `tests/test_alarm.c`)
- [~] T3.3 — Host unit tests in place (`tests/run.sh`); threshold tuning needs real hardware

## M4 — Actuator, Hardware & Repo (owner: M4)

- [x] T4.1 — Melody PWM player on TIM3_CH1 (`App/melody.c` + `App/songs.c`)
- [~] T4.2+ — DS1302 driver (`App/ds1302.c`) + `uart_link` (`App/uart_link.c`) + `app` superloop done and compiling; final on-hardware assembly + releases pending a board

## Build / test

- Host logic tests (no ARM toolchain): `./tests/run.sh` — link codec, wave FSM, alarm manager.
- Server tests: `cd server && npm test` (`server/package.json`; Node built-ins only, no deps).
- STM32 firmware: `firmware-stm32/build.sh` (auto-finds the CubeIDE toolchain) → `.elf/.hex/.bin`. Flash: drag-drop the `.bin` onto the `NODE_F411RE` drive, or `st-flash write build/Debug/smart_alarm_f411re.bin 0x08000000`.
- ESP32 firmware: `firmware-esp32/build.sh [serial-port]` (needs `arduino-cli` + `esp32:esp32` core + `ArduinoJson`). `link_protocol.[ch]` is symlinked into the sketch so the framing codec is shared, not copied. Fill `secrets.h` before flashing.

## Not in this repo yet

Both firmwares **compile** (STM32 via GCC-ARM, ESP32 via arduino-cli) but are
**unverified on hardware**. Needs a bench test on the real NUCLEO + ESP32 +
modules: STM32 HAL timing (DS1302 bit-bang, PWM duty, UART IRQ, button/LED) and
the ESP32 bridge (Wi-Fi, NTP, live NETPIE round-trips, UART ACK handshake).
`server/simulate-esp32.js` still works as a no-hardware stand-in for the whole
device side when driving the dashboard.
