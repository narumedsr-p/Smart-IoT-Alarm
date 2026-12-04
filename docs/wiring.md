# Wiring reference

One table, one row per wire. The running number is the wire count — see the
total at the bottom. Source of truth is `smart_alarm_design.pdf` §2 (Pin map
and wiring) and the firmware pin assignments (`firmware-stm32/App/*.c`,
`firmware-esp32/smart_alarm_esp32.ino`); if they disagree, those win and this
file is stale.

Boards: **NUCLEO-F411RE** (STM32F411RE) + **YD-ESP32-S3** (ESP32-S3).
STM32, DS1302 and the buzzer are 3.3 V and connect directly. **The HC-SR04 is a
5 V part** — power its VCC from 5 V. Its Echo line is 5 V, but PA8 is 5V-tolerant
(FT) on the STM32F411, so Echo can wire **directly** to PA8; a 5V→3.3 V divider
is optional (safety margin only).

| # | Signal | From (NUCLEO) | To | Note |
|--:|---|---|---|---|
| | **ESP32 link — USART1, 115200 8N1, crossover (TX → other board's RX)** | | | |
| 1 | UART TX | `PA9` (D8) | ESP32 `GPIO4` (RX) | STM TX → ESP RX |
| 2 | UART RX | `PA10` (D2) | ESP32 `GPIO5` (TX) | ESP TX → STM RX |
| 3 | GND | `GND` (CN6) | ESP32 `GND` | common ground, required |
| | **DS1302 RTC** | | | |
| 4 | RTC CE | `PC0` (A5) | DS1302 RST | high during transfer |
| 5 | RTC IO | `PC1` (A4) | DS1302 DAT | bidirectional |
| 6 | RTC SCLK | `PC2` (CN7-35) | DS1302 CLK | rising-edge latch |
| 7 | Power | `3V3` (CN6) | DS1302 VCC | battery keeps time when off |
| 8 | Ground | `GND` (CN6) | DS1302 GND | |
| | **HC-SR04 ultrasonic distance sensor** (hand-wave input) | | | |
| 9 | Trig | `PB0` (A3) | HC-SR04 Trig | 10 µs pulse out |
| 10 | Echo | `PA8` (D7) | HC-SR04 Echo | direct OK (PA8 is 5V-tolerant); divider optional |
| 11 | Power | **`5V`** (CN6) | HC-SR04 VCC | HC-SR04 needs 5 V |
| 12 | Ground | `GND` (CN6) | HC-SR04 GND | |
| | **KY-006 passive buzzer** (alarm sound) | | | |
| 13 | PWM | `PA6` TIM3_CH1 (D12) | Buzzer S (signal) | tone, not DC |
| 14 | Power | `3V3` (CN6) | Buzzer VCC | |
| 15 | Ground | `GND` (CN6) | Buzzer GND | |

**Total: 15 wires** — 3 to the ESP32, 5 to the DS1302, 4 to the HC-SR04, 3 to
the buzzer.

- The ESP32 runs off its own USB; the boards share **only** GND and the two
  UART data lines. Do not cross-wire 3V3 between them.
- Everything is 3.3 V **except the HC-SR04** (5 V VCC, Echo divided down to 3.3 V).
- Most common mistake: the UART is a **crossover** — TX wires to the other
  board's RX, never TX→TX.

## On-board, no wiring needed

| Function | STM32 pin | note |
|---|---|---|
| Status LED (LD2) | `PA5` (D13) | lit while RINGING |
| User button (B1) | `PC13` | press = test ring / cancel |
| Debug log (USART2 → ST-LINK VCP) | `PA2`/`PA3` (D1/D0) | leave D0/D1 free |
