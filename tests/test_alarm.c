#include "alarm_manager.h"
#include "melody.h"
#include <stdio.h>
#include <string.h>

/* alarm_manager plays this song on ring; a 1-note dummy is enough here. */
const note_t alarm_song[] = { { 440, 200 } };
const size_t alarm_song_len = 1;

/* melody stub counters */
extern int g_melody_playing, g_melody_play_calls, g_melody_stop_calls;
void fake_ram_wipe(void);

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* captured events */
static alarm_evt_t log_[64];
static int nlog;
static void on_evt(const alarm_evt_t *e) { if (nlog < 64) log_[nlog++] = *e; }
static int count_type(alarm_evt_type_t t)
{
    int n = 0; for (int i = 0; i < nlog; i++) if (log_[i].type == t) n++; return n;
}
static alarm_evt_t *last_of(alarm_evt_type_t t)
{
    for (int i = nlog - 1; i >= 0; i--) if (log_[i].type == t) return &log_[i];
    return NULL;
}

static rtc_time_t rt(uint8_t hh, uint8_t mm, uint8_t ss, uint8_t wday, uint8_t day)
{
    rtc_time_t t = { 26, 1, day, hh, mm, ss, wday };
    return t;
}

static void fresh(void)
{
    fake_ram_wipe();
    alarm_init();
    alarm_set_event_cb(on_evt);
    nlog = 0;
    g_melody_play_calls = g_melody_stop_calls = g_melody_playing = 0;
}

int main(void)
{
    /* --- empty device is IDLE --- */
    fresh();
    CHECK(alarm_state() == ALM_IDLE);

    /* --- arm, wrong day doesn't fire, right day rings --- */
    alarm_cfg_t mon = { 7, 0, 0, 0x01 /*Mon*/, 3, true };
    CHECK(alarm_arm(0, &mon));
    CHECK(alarm_state() == ALM_ARMED);

    rtc_time_t tue = rt(7, 0, 0, 2, 6);
    alarm_tick(&tue, WAVE_NONE, 1000);
    CHECK(alarm_state() == ALM_ARMED);              /* Mon-only: stays armed */

    rtc_time_t monday = rt(7, 0, 0, 1, 5);
    alarm_tick(&monday, WAVE_NONE, 2000);
    CHECK(alarm_state() == ALM_RINGING);
    CHECK(alarm_ringing_slot() == 0);
    CHECK(g_melody_playing == 1);
    CHECK(count_type(ALM_EVT_RINGING) == 1);

    /* same second next tick must not re-fire */
    alarm_tick(&monday, WAVE_NONE, 2000);
    CHECK(count_type(ALM_EVT_RINGING) == 1);

    /* three waves dismiss it; repeating alarm stays armed, no DISARMED */
    alarm_tick(&monday, WAVE_COUNTED, 3000);
    alarm_tick(&monday, WAVE_COUNTED, 4000);
    CHECK(count_type(ALM_EVT_WAV) == 2);
    alarm_tick(&monday, WAVE_COUNTED, 7000);        /* 3rd -> dismiss */
    CHECK(count_type(ALM_EVT_DISMISSED) == 1);
    CHECK(last_of(ALM_EVT_DISMISSED)->sec == 5);    /* (7000-2000)/1000 */
    CHECK(count_type(ALM_EVT_DISARMED) == 0);
    CHECK(alarm_state() == ALM_ARMED);
    CHECK(g_melody_playing == 0);

    /* --- one-shot self-disarms after dismiss --- */
    fresh();
    alarm_cfg_t once = { 7, 5, 0, 0x00 /*one-shot*/, 1, true };
    CHECK(alarm_arm(1, &once));
    rtc_time_t t705 = rt(7, 5, 0, 3, 8);            /* any day fires */
    alarm_tick(&t705, WAVE_NONE, 1000);
    CHECK(alarm_ringing_slot() == 1);
    alarm_tick(&t705, WAVE_COUNTED, 2000);          /* target 1 -> dismiss */
    CHECK(count_type(ALM_EVT_DISMISSED) == 1);
    CHECK(count_type(ALM_EVT_DISARMED) == 1);
    CHECK(alarm_state() == ALM_IDLE);               /* nothing left armed */

    /* --- collision: lower id rings, other is skipped --- */
    fresh();
    alarm_cfg_t a = { 8, 0, 0, 0x7F, 2, true };
    CHECK(alarm_arm(2, &a));
    CHECK(alarm_arm(3, &a));
    rtc_time_t t800 = rt(8, 0, 0, 1, 5);
    alarm_tick(&t800, WAVE_NONE, 1000);
    CHECK(alarm_ringing_slot() == 2);               /* lower id wins */
    CHECK(count_type(ALM_EVT_RINGING) == 1);
    CHECK(count_type(ALM_EVT_SKIPPED) == 1);
    CHECK(last_of(ALM_EVT_SKIPPED)->slot == 3);

    /* --- clear_all blocked while ringing; CAN,T stops a test ring --- */
    fresh();
    alarm_force_ring(5);
    CHECK(alarm_ringing_slot() == -2);
    CHECK(!alarm_clear_all());                       /* NAK BUSY */
    alarm_cancel_test();
    CHECK(alarm_state() == ALM_IDLE);
    CHECK(g_melody_playing == 0);

    /* --- CAN on ringing slot stops it with no DISMISSED --- */
    fresh();
    CHECK(alarm_arm(0, &mon));
    alarm_tick(&monday, WAVE_NONE, 1000);
    CHECK(alarm_ringing_slot() == 0);
    CHECK(alarm_cancel(0));
    CHECK(alarm_state() == ALM_IDLE);
    CHECK(count_type(ALM_EVT_DISMISSED) == 0);
    CHECK(g_melody_playing == 0);

    /* --- persistence across reboot --- */
    fresh();
    CHECK(alarm_arm(0, &mon));
    alarm_init();                                    /* reload from RAM */
    CHECK(alarm_state() == ALM_ARMED);

    /* --- validation --- */
    fresh();
    alarm_cfg_t bad_slot = mon;
    CHECK(!alarm_arm(4, &bad_slot));                 /* NAK SLOT */
    alarm_cfg_t bad_time = { 25, 0, 0, 0x01, 3, true };
    CHECK(!alarm_arm(0, &bad_time));                 /* NAK ARG */
    alarm_cfg_t bad_wave = { 7, 0, 0, 0x01, 99, true };
    CHECK(!alarm_arm(0, &bad_wave));                 /* NAK ARG */

    printf(fails ? "test_alarm: %d FAILED\n" : "test_alarm: OK\n", fails);
    return fails ? 1 : 0;
}
