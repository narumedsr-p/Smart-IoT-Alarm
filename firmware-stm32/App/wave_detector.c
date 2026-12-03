#include "wave_detector.h"

/* Defaults from the design (M3 tunes in T3.3). */
static wave_cfg_t cfg = { .t_min = 40, .t_max = 600, .t_gap = 150,
                          .t_release = 300, .t_idle = 8000 };

typedef enum { S_CLEAR, S_PRESENT, S_HOLD, S_COOLDOWN } state_t;

static state_t  state;
static uint32_t present_t0;   /* when IR went active in PRESENT */
static uint32_t mark;         /* cooldown start, or hold-release start */
static uint32_t last_count;   /* for idle reset */
static bool     releasing;    /* in HOLD, IR currently off and timing release */
static uint8_t  count;

void wave_init(const wave_cfg_t *c)
{
    if (c) cfg = *c;
    wave_reset();
}

void wave_reset(void)
{
    state = S_CLEAR;
    releasing = false;
    count = 0;
    present_t0 = mark = last_count = 0;
}

uint8_t wave_count(void) { return count; }

wave_event_t wave_update(bool ir_active, uint32_t now_ms)
{
    switch (state) {
    case S_CLEAR:
        if (cfg.t_idle && count && (now_ms - last_count) >= cfg.t_idle) count = 0;
        if (ir_active) { present_t0 = now_ms; state = S_PRESENT; }
        return WAVE_NONE;

    case S_PRESENT: {
        uint32_t dt = now_ms - present_t0;
        if (ir_active) {
            if (dt > cfg.t_max) { state = S_HOLD; releasing = false; return WAVE_CHEAT; }
            return WAVE_NONE;
        }
        /* IR just released */
        if (dt < cfg.t_min) { state = S_CLEAR; return WAVE_NONE; }   /* glitch */
        if (dt <= cfg.t_max) {
            count++; last_count = now_ms;
            mark = now_ms; state = S_COOLDOWN;
            return WAVE_COUNTED;
        }
        /* released after too long (sampling missed the hold) -> cheat, no count */
        mark = now_ms; state = S_COOLDOWN;
        return WAVE_CHEAT;
    }

    case S_HOLD:
        if (ir_active) { releasing = false; }
        else {
            if (!releasing) { releasing = true; mark = now_ms; }
            else if ((now_ms - mark) >= cfg.t_release) {
                mark = now_ms; state = S_COOLDOWN;
            }
        }
        return WAVE_NONE;

    case S_COOLDOWN:
        if ((now_ms - mark) >= cfg.t_gap) state = S_CLEAR;
        return WAVE_NONE;
    }
    return WAVE_NONE;
}
