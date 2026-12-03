#include "wave_detector.h"
#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* cfg: t_min=40 t_max=600 t_gap=150 t_release=300 t_idle=8000 (defaults) */
static const wave_cfg_t CFG = { 40, 600, 150, 300, 8000 };

/* hold IR active from t..t+dur, sampling every 10ms; returns last event seen */
static wave_event_t pulse(uint32_t t, uint32_t dur)
{
    wave_event_t ev = WAVE_NONE, e;
    for (uint32_t k = 0; k <= dur; k += 10)
        if ((e = wave_update(true, t + k)) != WAVE_NONE) ev = e;
    return ev;
}

int main(void)
{
    wave_init(&CFG);

    /* a clean 200ms wave counts once */
    pulse(1000, 200);
    wave_event_t e = wave_update(false, 1210);     /* release */
    CHECK(e == WAVE_COUNTED);
    CHECK(wave_count() == 1);

    /* glitch < t_min does not count */
    wave_update(false, 1400);                      /* let cooldown pass */
    wave_update(false, 1500);
    pulse(2000, 20);
    e = wave_update(false, 2022);
    CHECK(e == WAVE_NONE);
    CHECK(wave_count() == 1);

    /* held too long -> cheat, no count, then release leaves HOLD */
    e = WAVE_NONE;
    for (uint32_t k = 0; k <= 800; k += 10) {
        wave_event_t x = wave_update(true, 3000 + k);
        if (x != WAVE_NONE) e = x;
    }
    CHECK(e == WAVE_CHEAT);
    CHECK(wave_count() == 1);                       /* cheat added nothing */
    /* release for > t_release, then cooldown clears */
    for (uint32_t k = 0; k <= 400; k += 10) wave_update(false, 3900 + k);

    /* second genuine wave counts (reaches 2) */
    pulse(5000, 200);
    e = wave_update(false, 5210);
    CHECK(e == WAVE_COUNTED);
    CHECK(wave_count() == 2);

    /* idle longer than t_idle (measured from the last count at 5210) resets.
       First settle out of cooldown into CLEAR, where the idle check runs. */
    wave_update(false, 5400);
    CHECK(wave_count() == 2);
    wave_update(false, 5210 + 8000 + 100);
    CHECK(wave_count() == 0);

    printf(fails ? "test_wave: %d FAILED\n" : "test_wave: OK\n", fails);
    return fails ? 1 : 0;
}
