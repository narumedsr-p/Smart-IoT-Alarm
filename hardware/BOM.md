# Bill of materials

Everything needed to build one unit. Wiring (which pin to which pin) is in
[`../docs/wiring.md`](../docs/wiring.md); this is just the shopping list.

| # | Part | Qty | Notes |
|--:|---|:--:|---|
| 1 | NUCLEO-F411RE dev board | 1 | STM32F411RE; on-board ST-LINK (USB flashing + VCP), LD2, B1 |
| 2 | YD-ESP32-23 (ESP32-WROOM-32) | 1 | Wi-Fi bridge; any ESP32-WROOM-32 dev board works |
| 3 | DS1302 RTC module | 1 | real-time clock; keeps time on battery when powered off |
| 4 | CR2032 coin cell | 1 | battery for the DS1302 |
| 5 | HC-SR04 ultrasonic sensor | 1 | hand-wave input (distance); **5 V part** |
| 6 | KY-006 passive buzzer | 1 | alarm sound; driven by PWM (not an active buzzer) |
| 7 | Resistor 1 kΩ | 1 | HC-SR04 Echo divider (series) |
| 8 | Resistor 2 kΩ | 1 | HC-SR04 Echo divider (to GND) — drops 5 V Echo to ~3.3 V |
| 9 | Breadboard | 1 | half-size is enough |
| 10 | Jumper wires (M-M / M-F) | ~20 | 15 signal/power leads + spares |
| 11 | USB cable for NUCLEO | 1 | mini-USB (ST-LINK) — check your board's connector |
| 12 | USB cable for ESP32 | 1 | micro-USB or USB-C depending on the YD board |

## Notes

- **The HC-SR04 Echo line is 5 V** — it must go through the 1 kΩ + 2 kΩ divider
  (items 7–8) before reaching STM32 pin PA8, or the pin can be damaged. Trig,
  the buzzer, and the DS1302 are all fine at 3.3 V.
- The two boards are powered from their own USB cables and share only GND + the
  two UART data lines. See `docs/wiring.md`.
- No external programmer needed: the NUCLEO's on-board ST-LINK flashes over USB
  (drag-and-drop `.bin`, or `st-flash`).
