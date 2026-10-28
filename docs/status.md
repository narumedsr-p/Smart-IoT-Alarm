# Task status

Task IDs and ownership (M1–M4) match `smart_alarm_design.pdf` §3 (Team Roles
and Work Breakdown). This file only tracks done vs. not-started; it does not
duplicate the estimates/dependencies table — see the PDF for those.

## Phase 0 — Foundations

- [x] T0.1 — UART protocol + cloud schema + module headers frozen (`docs/protocol.md`)
- [x] T0.2 — Repo + folder skeleton
- [ ] T0.3 — F411RE CubeMX `.ioc`, pin map, BOM

## M1 — Cloud & Dashboard (owner: M1)

- [x] T1.1 — Cloud project, credentials, shadow rules
- [x] T1.2 — Dashboard UI (alarm list, status card, test ring)
- [x] T1.3 — Dashboard ↔ NETPIE shadow, confirmed/not-confirmed state
- [ ] T1.4 — Cloud ↔ ESP32 end-to-end test (blocked on T2.4 — no ESP32 firmware yet; `server/simulate-esp32.js` substitutes for now)

## M2 — ESP32 & Link (owner: M2)

- [ ] T2.1 — ESP32 Wi-Fi manager + NTP
- [ ] T2.2 — `protocol/` library: framing, checksum, ACK/retry, host tests
- [ ] T2.3 — Cloud client on ESP32
- [ ] T2.4 — Bridge: per-slot diff → `ALM`/`CAN`, resync, heartbeat
- [ ] T2.5 — `TIM` handler on STM32

## M3 — Logic & Sensors (owner: M3)

- [ ] T3.1 — KY-032 wiring + wave FSM
- [ ] T3.2 — Alarm manager (4 slots, weekday mask, once-per-day firing)
- [ ] T3.3 — Unit tests + threshold tuning

## M4 — Actuator, Hardware & Repo (owner: M4)

- [ ] T4.1 — Buzzer wiring + PWM tone generation
- [ ] T4.2+ — DS1302 driver, `uart_link`, final assembly, releases

## Not in this repo yet

`protocol/`, `firmware-esp32/`, `firmware-stm32/`, `hardware/` don't exist as
directories. Everything under M2/M3/M4 above is blocked on those being
created — none of it can be verified without the actual boards.
