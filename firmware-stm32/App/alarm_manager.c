#include "alarm_manager.h"
#include "melody.h"
#include "songs.h"
#include <string.h>

#define RAM_MAGIC 0xA5
#define SLOT_BYTES 7                 /* hh,mm,ss,days,waves,armed,last_fired */

static alarm_cfg_t   slots[ALARM_SLOTS];
static uint8_t       last_fired[ALARM_SLOTS];   /* day-of-month, 0 = not today */
static alarm_state_t state;
static int8_t        ring_slot;      /* -1 none, -2 test, 0..3 real */
static uint8_t       ring_target, ring_waves;
static uint32_t      ring_start_ms;
static alarm_evt_cb_t evt_cb;

static void emit(const alarm_evt_t *e) { if (evt_cb) evt_cb(e); }

static bool any_armed(void)
{
    for (int i = 0; i < ALARM_SLOTS; i++) if (slots[i].armed) return true;
    return false;
}

static alarm_state_t idle_or_armed(void)
{
    return any_armed() ? ALM_ARMED : ALM_IDLE;
}

static bool cfg_valid(const alarm_cfg_t *c)
{
    return c->hh < 24 && c->mm < 60 && c->ss < 60 &&
           c->waves >= 1 && c->waves <= 20 && c->days <= 127;
}

static void persist(void)
{
    uint8_t buf[1 + ALARM_SLOTS * SLOT_BYTES];
    buf[0] = RAM_MAGIC;
    for (int i = 0; i < ALARM_SLOTS; i++) {
        uint8_t *p = &buf[1 + i * SLOT_BYTES];
        p[0] = slots[i].hh; p[1] = slots[i].mm; p[2] = slots[i].ss;
        p[3] = slots[i].days; p[4] = slots[i].waves;
        p[5] = slots[i].armed ? 1 : 0; p[6] = last_fired[i];
    }
    ds1302_ram_write(0, buf, sizeof buf);
}

void alarm_set_event_cb(alarm_evt_cb_t cb) { evt_cb = cb; }

bool alarm_init(void)
{
    uint8_t buf[1 + ALARM_SLOTS * SLOT_BYTES];
    memset(slots, 0, sizeof slots);
    memset(last_fired, 0, sizeof last_fired);
    ring_slot = -1;
    ring_target = ring_waves = 0;
    ring_start_ms = 0;
    if (ds1302_ram_read(0, buf, sizeof buf) && buf[0] == RAM_MAGIC) {
        for (int i = 0; i < ALARM_SLOTS; i++) {
            const uint8_t *p = &buf[1 + i * SLOT_BYTES];
            alarm_cfg_t c = { p[0], p[1], p[2], p[3], p[4], p[5] != 0 };
            if (c.armed && !cfg_valid(&c)) c.armed = false;  /* reject garbage */
            slots[i] = c;
            last_fired[i] = p[6];
        }
    }
    state = idle_or_armed();
    return true;
}

static bool day_matches(uint8_t days, uint8_t wday)
{
    if (days == 0) return true;                       /* one-shot: any day */
    return (days >> (wday - 1)) & 1u;                 /* wday 1..7, Mon=1 */
}

static bool is_due(int s, const rtc_time_t *now)
{
    const alarm_cfg_t *c = &slots[s];
    return c->armed && last_fired[s] != now->day &&
           c->hh == now->hh && c->mm == now->mm && c->ss == now->ss &&
           day_matches(c->days, now->wday);
}

static void start_ring(int s, uint32_t now_ms)
{
    ring_slot = (int8_t)s;
    ring_target = slots[s].waves;
    ring_waves = 0;
    ring_start_ms = now_ms;
    state = ALM_RINGING;
    melody_play(alarm_song, alarm_song_len, true);
    alarm_evt_t e = { .type = ALM_EVT_RINGING, .slot = (int8_t)s };
    emit(&e);
}

static void dismiss_real(uint32_t now_ms)
{
    int s = ring_slot;
    melody_stop();
    alarm_evt_t e = { .type = ALM_EVT_DISMISSED, .slot = (int8_t)s,
                      .sec = (uint16_t)((now_ms - ring_start_ms) / 1000) };
    emit(&e);
    if (slots[s].days == 0) {                          /* one-shot: self-disarm */
        slots[s].armed = false;
        alarm_evt_t d = { .type = ALM_EVT_DISARMED, .slot = (int8_t)s };
        emit(&d);
    }
    ring_slot = -1;
    state = ALM_DISMISSED;
    persist();
}

void alarm_tick(const rtc_time_t *now, wave_event_t ev, uint32_t now_ms)
{
    /* 1. progress the active ring */
    if (state == ALM_RINGING && ev == WAVE_COUNTED) {
        ring_waves++;
        if (ring_slot >= 0) {
            alarm_evt_t w = { .type = ALM_EVT_WAV, .slot = ring_slot,
                              .cnt = ring_waves, .target = ring_target };
            emit(&w);
        }
        if (ring_waves >= ring_target) {
            if (ring_slot >= 0) dismiss_real(now_ms);
            else { melody_stop(); ring_slot = -1; state = ALM_DISMISSED; }
        }
    }

    /* 2. settle a finished ring back to ARMED/IDLE */
    if (state == ALM_DISMISSED) state = idle_or_armed();

    /* 3. scan slots that come due this second */
    for (int s = 0; s < ALARM_SLOTS; s++) {
        if (!is_due(s, now)) continue;
        last_fired[s] = now->day;
        if (state != ALM_RINGING) {
            start_ring(s, now_ms);
            persist();                                 /* save last_fired */
        } else {                                       /* collision -> skip */
            alarm_evt_t sk = { .type = ALM_EVT_SKIPPED, .slot = (int8_t)s };
            emit(&sk);
            if (slots[s].days == 0) {
                slots[s].armed = false;
                alarm_evt_t d = { .type = ALM_EVT_DISARMED, .slot = (int8_t)s };
                emit(&d);
            }
            persist();
        }
    }
}

bool alarm_arm(uint8_t slot, const alarm_cfg_t *cfg)
{
    if (slot >= ALARM_SLOTS) return false;             /* NAK SLOT */
    if (!cfg_valid(cfg)) return false;                 /* NAK ARG */
    slots[slot] = *cfg;
    last_fired[slot] = 0;                              /* may fire again today */
    if (state != ALM_RINGING) state = idle_or_armed();
    persist();
    return true;
}

bool alarm_cancel(uint8_t slot)
{
    if (slot >= ALARM_SLOTS) return false;             /* NAK SLOT */
    bool was_ringing_this = (state == ALM_RINGING && ring_slot == slot);
    slots[slot].armed = false;
    if (was_ringing_this) {                            /* stop, no DISMISSED */
        melody_stop();
        ring_slot = -1;
        state = idle_or_armed();
    } else if (state != ALM_RINGING) {
        state = idle_or_armed();
    }
    persist();
    return true;
}

bool alarm_clear_all(void)
{
    if (state == ALM_RINGING) return false;            /* NAK BUSY */
    for (int i = 0; i < ALARM_SLOTS; i++) slots[i].armed = false;
    state = ALM_IDLE;
    persist();
    return true;
}

void alarm_cancel_test(void)
{
    if (state == ALM_RINGING && ring_slot == -2) {
        melody_stop();
        ring_slot = -1;
        state = idle_or_armed();
    }
}

void alarm_force_ring(uint8_t waves)
{
    if (state == ALM_RINGING) return;                  /* don't interrupt */
    ring_slot = -2;
    ring_target = waves < 1 ? 1 : waves;
    ring_waves = 0;
    ring_start_ms = 0;
    state = ALM_RINGING;
    melody_play(alarm_song, alarm_song_len, true);
}

alarm_state_t alarm_state(void)   { return state; }
int8_t  alarm_ringing_slot(void)  { return (state == ALM_RINGING) ? ring_slot : -1; }
uint8_t alarm_ring_waves(void)    { return (state == ALM_RINGING) ? ring_waves : 0; }
uint8_t alarm_ring_target(void)   { return ring_target; }
