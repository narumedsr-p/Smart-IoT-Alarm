# Smart IoT Alarm

Embedded systems final project (4-member team): a wake-up alarm clock where the
clock itself (NUCLEO-F411RE + ESP32) is the source of truth, and a cloud
dashboard is just a remote control. Dismissing an alarm requires waving a hand
over an HC-SR04 ultrasonic distance sensor a target number of times (anti-cheat
for snoozing); the alarm sound is a KY-006 passive buzzer.

Full design — architecture diagrams, sequence flows, module APIs, work
breakdown — is in [`smart_alarm_design.pdf`](smart_alarm_design.pdf)
(source: `smart_alarm_design.tex`). `docs/` holds the reference tables pulled
out of it — [`protocol.md`](docs/protocol.md), [`wiring.md`](docs/wiring.md),
[`status.md`](docs/status.md) — so they're diffable and don't need LaTeX to read.

## Status

| Layer | State |
|---|---|
| Cloud dashboard (`dashboard/`) | Built, wired to NETPIE shadow |
| NETPIE proxy (`server/`) | Built, tested (`server/server.test.js`) |
| ESP32 behavior simulator (`server/simulate-esp32.js`) | Built — stands in for real firmware |
| `protocol/` UART library | Built, host-tested (`tests/run.sh`) |
| `firmware-esp32/` (Wi-Fi/NTP/UART bridge) | Written, compiles (`arduino-cli`); untested on hardware |
| `firmware-stm32/` (alarm logic, wave FSM, melody, RTC) | Written, compiles (GCC-ARM); untested on hardware |
| `hardware/` (wiring, BOM) | Wiring ([`docs/wiring.md`](docs/wiring.md)) + BOM ([`hardware/BOM.md`](hardware/BOM.md)) documented |

See [`docs/status.md`](docs/status.md) for the task-by-task breakdown.

## Hardware & wiring

Two boards — **NUCLEO-F411RE** + **YD-ESP32-23** (ESP32-WROOM-32) — all 3.3 V
logic, so they connect directly with no level shifter. Full per-wire table
(STM32 ↔ DS1302 / HC-SR04 / buzzer, power, on-board pins) is in
[`docs/wiring.md`](docs/wiring.md).

The ESP32 ↔ STM32 UART (USART1, 115200 8N1) is a **crossover** — TX always goes
to the other board's RX:

| STM32 (NUCLEO-F411RE) | dir | ESP32 (YD-ESP32-23) |
|---|:--:|---|
| `PA9` USART1_TX (D8) | ──► | `GPIO18` (ESP32 RX) |
| `PA10` USART1_RX (D2) | ◄── | `GPIO17` (ESP32 TX) |
| `GND` (CN6) | ─── | `GND` (common ground, required) |

## Repo layout

```
dashboard/        Web UI — talks only to server/, never to NETPIE directly
dashboard-mock/    Earlier snapshot of the dashboard with mock data (pre-cloud), kept for reference
server/           NETPIE shadow proxy + static file server (server.js), ESP32 simulator (simulate-esp32.js)
protocol/         Shared UART frame codec (link_protocol.[ch]) — used by both firmwares
firmware-stm32/   STM32F411 app: wave FSM, alarm manager, DS1302, melody, UART link (build.sh)
firmware-esp32/   ESP32 Wi-Fi/NTP/NETPIE bridge sketch (build.sh)
tests/            Host unit tests for the pure-C logic (run.sh, no board needed)
docs/             Protocol + wiring + status reference tables (see smart_alarm_design.pdf for the full design)
```

## Running the dashboard + proxy

Requires Node 22+ (uses built-in `fetch`, no npm dependencies).

```bash
cp server/.env.example server/.env   # fill in NETPIE_CLIENT_ID and NETPIE_TOKEN
node server/server.js                # http://localhost:8787
```

Run the test:

```bash
node server/server.test.js
```

## Simulating the device

Until `firmware-esp32/` + `firmware-stm32/` exist, run a fake device against
the same NETPIE shadow instead of real hardware:

```bash
node server/simulate-esp32.js
```

Never run this at the same time as real ESP32 firmware — both use the same
device identity and will fight over the same shadow.

## Docker

```bash
docker compose up --build        # dev, binds 8787
docker compose -f docker-compose.prod.yml up --build   # behind an external `edge` network
```
