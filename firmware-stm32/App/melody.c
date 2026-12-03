/* melody.c -- non-blocking PWM tone player on TIM3_CH1 (M4, T4.1/T4.3).
   TIM3 runs at f_tick = 1 MHz (PSC=99). For a note of frequency f:
   ARR = 1e6/f - 1, CCR = (ARR+1)/2 (50% duty). Rest => CCR = 0.
   melody_tick() advances notes with a 10 ms silent gap between them. */
#include "melody.h"
#include "main.h"          /* HAL, htim3 types */

#define F_TICK    1000000u
#define GAP_MS    10u

static TIM_HandleTypeDef *htimp;
static uint32_t           channel;
static const note_t      *song;
static size_t             song_len;
static size_t             idx;
static bool               loop_on;
static bool               playing;
static enum { PH_TONE, PH_GAP } phase;
static uint32_t           phase_end;

static void set_tone(uint16_t f)
{
    if (f == 0) { __HAL_TIM_SET_COMPARE(htimp, channel, 0); return; }
    uint32_t arr = F_TICK / f - 1u;
    __HAL_TIM_SET_AUTORELOAD(htimp, arr);
    __HAL_TIM_SET_COMPARE(htimp, channel, (arr + 1) / 2);
}

void melody_init(void *htim, uint32_t ch)
{
    htimp = (TIM_HandleTypeDef *)htim;
    channel = ch;
    playing = false;
}

void melody_play(const note_t *s, size_t len, bool loop)
{
    if (!s || len == 0) return;
    song = s; song_len = len; loop_on = loop;
    idx = 0; playing = true;
    HAL_TIM_PWM_Start(htimp, channel);
    set_tone(song[0].freq_hz);
    phase = PH_TONE;
    phase_end = HAL_GetTick() + song[0].dur_ms;
}

void melody_stop(void)
{
    playing = false;
    if (htimp) {
        set_tone(0);
        HAL_TIM_PWM_Stop(htimp, channel);
    }
}

void melody_tick(uint32_t now_ms)
{
    if (!playing) return;
    if ((int32_t)(now_ms - phase_end) < 0) return;   /* still in current phase */

    if (phase == PH_TONE) {                           /* note done -> silent gap */
        set_tone(0);
        phase = PH_GAP;
        phase_end = now_ms + GAP_MS;
        return;
    }
    /* gap done -> next note */
    if (++idx >= song_len) {
        if (!loop_on) { melody_stop(); return; }
        idx = 0;
    }
    set_tone(song[idx].freq_hz);
    phase = PH_TONE;
    phase_end = now_ms + song[idx].dur_ms;
}
