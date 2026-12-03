/* melody.h -- non-blocking PWM tone player (M4, T4.1/T4.3).
   Contract frozen here so alarm_manager and host tests can link a stub.
   On hardware the song drives TIM3_CH1 (KY-006 passive buzzer); see the design. */
#ifndef MELODY_H
#define MELODY_H

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t freq_hz;   /* 0 = rest */
    uint16_t dur_ms;
} note_t;

/* htim/channel are opaque to pure-logic callers; the real driver casts them.
   Declared as void* so alarm_manager and host tests need no HAL headers. */
void melody_init(void *htim, uint32_t channel);
void melody_play(const note_t *song, size_t len, bool loop);
void melody_stop(void);
void melody_tick(uint32_t now_ms);

#endif /* MELODY_H */
