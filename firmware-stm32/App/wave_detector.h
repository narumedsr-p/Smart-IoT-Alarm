/* wave_detector.h -- anti-cheat hand-wave FSM (M3, T3.1/T3.3).
   Pure logic, no HAL: the caller samples the HC-SR04 distance sensor and
   passes a "hand present" flag plus a millisecond clock. Unit-testable on PC.
   FSM: CLEAR -> PRESENT -> (HOLD cheat | COOLDOWN count++) -> CLEAR. */
#ifndef WAVE_DETECTOR_H
#define WAVE_DETECTOR_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { WAVE_NONE = 0, WAVE_COUNTED, WAVE_CHEAT } wave_event_t;

typedef struct {
    uint16_t t_min;      /* shorter present -> glitch, ignored */
    uint16_t t_max;      /* longer present -> HOLD (cheat), no count */
    uint16_t t_gap;      /* cooldown after a count before next can start */
    uint16_t t_release;  /* hand must be off this long to leave HOLD */
    uint16_t t_idle;     /* no count for this long -> reset count (0 = off) */
} wave_cfg_t;

void         wave_init(const wave_cfg_t *cfg);
wave_event_t wave_update(bool ir_active, uint32_t now_ms);
uint8_t      wave_count(void);
void         wave_reset(void);

#endif /* WAVE_DETECTOR_H */
