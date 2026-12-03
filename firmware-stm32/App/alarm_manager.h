/* alarm_manager.h -- 4-slot alarm scheduler + ring FSM (M3, T3.2).
   Pure logic: drives melody.h and persists to DS1302 RAM via ds1302.h, so it
   links fake_melody / fake_ds1302 for host tests. See docs/protocol.md
   "Alarm slot rules".

   DEVIATION from the frozen design header: outbound events (RINGING /
   DISMISSED / SKIPPED / DISARMED / WAV) are delivered through a callback set
   with alarm_set_event_cb(). The design's alarm_init(void) had no outbound
   path for these; the UART layer registers a callback that turns each into a
   $EVT/$WAV frame. alarm_cancel_test() is likewise added for the CAN,T case. */
#ifndef ALARM_MANAGER_H
#define ALARM_MANAGER_H

#include <stdbool.h>
#include <stdint.h>
#include "ds1302.h"
#include "wave_detector.h"

#define ALARM_SLOTS 4

typedef enum { ALM_IDLE, ALM_ARMED, ALM_RINGING, ALM_DISMISSED } alarm_state_t;

typedef struct {
    uint8_t hh, mm, ss;
    uint8_t days;    /* bit0=Mon..bit6=Sun; 0 = ring once (one-shot) */
    uint8_t waves;   /* 1..20 target */
    bool    armed;
} alarm_cfg_t;

typedef enum {
    ALM_EVT_RINGING,    /* slot */
    ALM_EVT_DISMISSED,  /* slot, sec */
    ALM_EVT_SKIPPED,    /* slot */
    ALM_EVT_DISARMED,   /* slot */
    ALM_EVT_WAV         /* slot, cnt, target */
} alarm_evt_type_t;

typedef struct {
    alarm_evt_type_t type;
    int8_t   slot;      /* 0..3 */
    uint8_t  cnt;       /* WAV: current wave count */
    uint8_t  target;    /* WAV: wave target */
    uint16_t sec;       /* DISMISSED: ring->dismiss seconds */
} alarm_evt_t;

typedef void (*alarm_evt_cb_t)(const alarm_evt_t *e);

void          alarm_set_event_cb(alarm_evt_cb_t cb);
bool          alarm_init(void);                              /* loads slots from DS1302 RAM */
bool          alarm_arm(uint8_t slot, const alarm_cfg_t *cfg); /* false -> NAK SLOT/ARG */
bool          alarm_cancel(uint8_t slot);                    /* false -> NAK SLOT */
bool          alarm_clear_all(void);                         /* false while ringing -> NAK BUSY */
void          alarm_cancel_test(void);                       /* CAN,T */
void          alarm_force_ring(uint8_t waves);               /* TST */
void          alarm_tick(const rtc_time_t *now, wave_event_t ev, uint32_t now_ms);
alarm_state_t alarm_state(void);
int8_t        alarm_ringing_slot(void);                      /* -1 none, -2 test */
uint8_t       alarm_ring_waves(void);                        /* progress of current ring */
uint8_t       alarm_ring_target(void);                       /* wave target of current ring */

#endif /* ALARM_MANAGER_H */
