# Smart IoT Alarm

Embedded systems final project (4-member team): a wake-up alarm clock where the
clock itself (NUCLEO-F411RE + ESP32-S3) is the source of truth, and a cloud
dashboard is just a remote control. Dismissing an alarm requires waving a hand
over a KY-032 sensor a target number of times (anti-cheat for snoozing).

Full design — architecture diagrams, sequence flows, module APIs, work
breakdown — is in [`smart_alarm_design.pdf`](smart_alarm_design.pdf)
(source: `smart_alarm_design.tex`). `docs/` holds the two reference tables
pulled out of it so they're diffable and don't need LaTeX to read.

## Status

| Layer | State |
|---|---|
| Cloud dashboard (`dashboard/`) | Built, wired to NETPIE shadow |
| NETPIE proxy (`server/`) | Built, tested (`server/server.test.js`) |
| ESP32 behavior simulator (`server/simulate-esp32.js`) | Built — stands in for real firmware |
| `protocol/` UART library | **Not started** |
| `firmware-esp32/` (Wi-Fi/NTP/UART bridge) | **Not started** |
| `firmware-stm32/` (alarm logic, wave FSM, melody, RTC) | **Not started** |
| `hardware/` (wiring, BOM) | **Not started** |

See [`docs/status.md`](docs/status.md) for the task-by-task breakdown.

## Repo layout

```
dashboard/        Web UI — talks only to server/, never to NETPIE directly
dashboard-mock/    Earlier snapshot of the dashboard with mock data (pre-cloud), kept for reference
server/           NETPIE shadow proxy + static file server (server.js), ESP32 simulator (simulate-esp32.js)
docs/             Protocol + status reference tables (see smart_alarm_design.pdf for the full design)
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
