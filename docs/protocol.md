# Protocol reference

Source of truth is `smart_alarm_design.pdf` §2 (Interface Contracts). This
file mirrors the two tables so they're greppable without a PDF reader; if
they ever disagree, the PDF wins and this file is stale.

## Cloud shadow (NETPIE `data.desired` / `data.reported`)

`<slot>` is `"0"`–`"3"`. A new alarm takes the lowest free slot; the
dashboard blocks a 5th. `state`, `rtc_time`, `test_ring` have no slot — they
belong to the whole device.

### `desired` (dashboard writes, device reads)

| Field | Type | Meaning |
|---|---|---|
| `alarms.<slot>.time` | `"HH:MM:SS"` | Alarm time, device local time (UTC+7) |
| `alarms.<slot>.days` | int 0–127 | Weekday mask, bit0=Mon … bit6=Sun; `0` = ring once |
| `alarms.<slot>.wave_target` | int 1–20 | Valid waves needed to dismiss |
| `alarms.<slot>.armed` | bool | `false` disarms the slot; deleting also disarms |
| `alarms.<slot>.label` | string | Dashboard-only, never sent over UART |
| `alarms.<slot>.exists` | bool | Dashboard-only bookkeeping (distinguishes "deleted" from "disarmed" after reload); device ignores it |
| `test_ring` / `test_waves` | int / int | Changing the nonce rings now with `test_waves` waves (demo) |
| `test_cancel` | int | Changing the nonce cancels an in-progress test ring |

### `reported` (device writes, dashboard reads)

| Field | Type | Meaning |
|---|---|---|
| `state` | enum | `IDLE \| ARMED \| RINGING \| DISMISSED` |
| `ring_slot` | int | Ringing slot; `-1` none, `-2` test ring |
| `alarms.<slot>.*` | as above | Echo of `time/days/wave_target/armed`, written only after STM32 `ACK` |
| `rtc_time` | `"HH:MM:SS"` | Device clock, refreshed by heartbeat |
| `wave_count` | int | Progress while ringing |
| `last_dismiss.slot` / `.sec` | int / int | Last dismissed slot + seconds from ring to dismiss |
| `last_skipped.slot` / `.at` | int / string | Slot that came due while another was ringing |
| `last_seen` | epoch | Online indicator on the dashboard |

The one exception to the desired/reported split: a finished one-shot alarm
has the device itself set `desired.alarms.<s>.armed = false`, so a later
resync can't re-arm it.

NETPIE 2020 has no native desired/reported split — this is a convention on
top of its single flat `data` object (`data.desired.*` / `data.reported.*`).
Every shadow read/write authenticates as the device's full read/write
credential (`Device <ClientID>:<Token>`), so it must never reach browser JS —
that's why `server/server.js` proxies it instead of the dashboard calling
NETPIE directly.

## UART link (ESP32 ↔ STM32, shared library in `protocol/link_protocol.[ch]`)

Physical wiring (crossover TX↔RX, pins, power): see `docs/wiring.md`.

Frame: `$<CMD>[,<arg>]**<XOR>\n`. `<XOR>` is the 2-digit hex XOR of all bytes
between `$` and `*`. 115200 baud, 8N1, 3.3V logic. Sender retries up to 3
times if no `ACK` within 200ms.

### ESP32 → STM32

| CMD | Args | Meaning |
|---|---|---|
| `TIM` | `YYMMDDhhmmss,w` | Set RTC from NTP; `w` = weekday 1–7 (Mon=1) |
| `ALM` | `slot,hhmmss,N,DD` | Arm slot 0–3: wave target `N`, `DD` = hex weekday mask (`00` = once). Overwrites the slot |
| `CAN` | `slot \| T` | Disarm the slot (stops melody if ringing); `T` cancels a ringing test ring |
| `CLR` | — | Disarm all slots (resync). `NAK,CLR,BUSY` while ringing |
| `TST` | `N` | Ring now with wave target `N` (demo) |
| `PNG` | — | Liveness check |

### STM32 → ESP32

| CMD | Args | Meaning |
|---|---|---|
| `ACK` / `NAK` | `cmd[,err]` | Result of every command; `err` ∈ `{SLOT, ARG, BUSY}` |
| `STA` | `state,hhmmss,ring_slot,cnt,N` | Heartbeat every 5s; `ring_slot` = `-` none, `T` test |
| `EVT` | `RINGING,slot` | Slot started ringing |
| `EVT` | `DISMISSED,slot,sec` | Waves reached `N` after `sec` seconds |
| `EVT` | `SKIPPED,slot` | Slot came due while another was ringing |
| `EVT` | `DISARMED,slot` | One-shot slot finished and disarmed itself |
| `WAV` | `slot,cnt,N` | Wave-count progress for the ringing slot |

### Alarm slot rules

- `ALARM_SLOTS = 4` (ids 0–3). Slot ≥4 → `NAK,...,SLOT`; bad time/N/mask → `NAK,...,ARG`.
- `ALM` overwrites its slot, `CAN` disarms it — both idempotent, so a retried frame is harmless.
- A slot fires when armed, today's bit is set in `DD` (or `DD=00`), and RTC is within ±1s of its time. Fires at most once per day.
- **One-shot** (`DD=00`): after ringing (dismissed or skipped), disarms itself and sends `EVT,DISARMED,slot`.
- **Collision**: a slot due while another rings does not interrupt it — `EVT,SKIPPED,slot`. Same-second collision: lower id wins.
- `CAN` on a ringing slot stops the melody without a `DISMISSED` event.
- `CAN,T` is the only way to stop a ringing `TST` early — `CLR` is blocked while ringing, and `CAN` otherwise needs a real slot.
- Slot table is written to DS1302 RAM after every `ALM`/`CAN`/`CLR`/self-disarm, loaded at boot.

### Bridge mapping (ESP32 translates both directions; STM32 never talks to the cloud)

| From | ESP32 action |
|---|---|
| `desired.alarms.<s>` changed, `armed=true` | send `$ALM,<s>,hhmmss,N,DD`; on `ACK` copy to `reported.alarms.<s>` |
| `armed=false` or slot deleted | send `$CAN,<s>`; on `ACK` set `reported.alarms.<s>.armed=false` |
| `$NAK,...` | leave `reported.alarms.<s>` unchanged — dashboard shows "not confirmed" |
| `desired.test_ring` changed | send `$TST,<test_waves>` |
| `desired.test_cancel` changed | send `$CAN,T` |
| Boot / Wi-Fi reconnect | send `$CLR`, then `$ALM` for every armed slot in `desired` — **except** a one-shot slot whose time has already passed: skip its `$ALM`, correct `desired.alarms.<s>.armed=false` instead; retry after `DISMISSED` if `NAK,CLR,BUSY` |
| `$STA,state,hhmmss,rs,cnt,N` | write `reported.state`, `rtc_time`, `ring_slot` (`-`→`-1`, `T`→`-2`), `wave_count`, `last_seen` |
| `$EVT,RINGING,<s>` | write `reported.state=RINGING`, `ring_slot=<s>` |
| `$WAV,<s>,cnt,N` | write `reported.wave_count=cnt` |
| `$EVT,DISMISSED,<s>,sec` | write `state=DISMISSED`, `ring_slot=-1`, `last_dismiss={<s>,sec}` |
| `$EVT,SKIPPED,<s>` | write `reported.last_skipped={<s>,rtc_time}` |
| `$EVT,DISARMED,<s>` | set **both** `reported.alarms.<s>.armed=false` and `desired.alarms.<s>.armed=false` (the only write to `desired`) |

**Why the one-shot resync exception**: a one-shot alarm disarms itself on the
STM32 the instant it rings, independent of Wi-Fi. If the ESP32's write-back
of that `armed=false` fails (device offline right when it fires), the
cloud's copy stays `armed=true`. Without the exception, the next resync
would re-send `$ALM` and re-arm an alarm that already fired — causing a
second ring the next day its mask matches "always". Same check also covers
a slot armed from the dashboard while the device was offline through its
whole scheduled time: it never rang, and the rule correctly leaves it
disarmed instead of firing a day late. One check, ESP32-side only, no new
persisted state.

`dashboard/src/cloud.js` is the client-side half of this contract — every
function there maps to exactly one row of the `desired` table above.
`server/simulate-esp32.js` is a software stand-in for the device-side half
(the `reported` writes and bridge-mapping behavior), used until
`firmware-esp32/` and `firmware-stm32/` exist.
