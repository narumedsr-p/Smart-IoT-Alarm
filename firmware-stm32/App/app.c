/* app.c -- STM32 superloop: sample HC-SR04, run the wave FSM + alarm manager,
   speak the UART protocol to the ESP32, drive LED/button. (M3+M4 integration)
   The device never touches the cloud; it only talks the $..** frame protocol. */
#include "app.h"
#include "main.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"
#include "wave_detector.h"
#include "alarm_manager.h"
#include "ds1302.h"
#include "melody.h"
#include "hcsr04.h"
#include "uart_link.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static rtc_time_t g_now;
static uint32_t   last_rtc_ms, last_sta_ms;
static volatile uint8_t btn_flag;

/* ---- helpers ---------------------------------------------------------- */

static void send(const char *cmd, const char *args)
{
    link_msg_t m;
    strncpy(m.cmd, cmd, sizeof m.cmd - 1); m.cmd[sizeof m.cmd - 1] = '\0';
    strncpy(m.args, args, sizeof m.args - 1); m.args[sizeof m.args - 1] = '\0';
    uart_link_send(&m);
}

static void ack(const char *cmd) { send("ACK", cmd); }

static void nak(const char *cmd, const char *err)
{
    char a[LINK_MAX_ARGS];
    snprintf(a, sizeof a, "%s,%s", cmd, err);
    send("NAK", a);
}

/* split args into up to n fields on ',' (destructive, like strtok). */
static int split(char *s, char *f[], int n)
{
    int c = 0;
    if (!*s) return 0;
    f[c++] = s;
    for (; *s && c < n; s++) {
        if (*s == ',') { *s = '\0'; f[c++] = s + 1; }
    }
    for (; *s; s++) if (*s == ',') *s = '\0';   /* terminate the last field */
    return c;
}

static bool two(const char *p, uint8_t *out)   /* 2 decimal digits */
{
    if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9') return false;
    *out = (uint8_t)((p[0] - '0') * 10 + (p[1] - '0'));
    return true;
}

static int hexb(const char *p)                 /* 2 hex digits -> 0..255 */
{
    int v = 0;
    for (int i = 0; i < 2; i++) {
        char c = p[i]; int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else return -1;
        v = v * 16 + d;
    }
    return v;
}

/* ---- outbound events from the alarm manager --------------------------- */

static void on_alarm_evt(const alarm_evt_t *e)
{
    char a[LINK_MAX_ARGS];
    switch (e->type) {
    case ALM_EVT_RINGING:   snprintf(a, sizeof a, "RINGING,%d", e->slot);   send("EVT", a); break;
    case ALM_EVT_DISMISSED: snprintf(a, sizeof a, "DISMISSED,%d,%u", e->slot, e->sec); send("EVT", a); break;
    case ALM_EVT_SKIPPED:   snprintf(a, sizeof a, "SKIPPED,%d", e->slot);   send("EVT", a); break;
    case ALM_EVT_DISARMED:  snprintf(a, sizeof a, "DISARMED,%d", e->slot);  send("EVT", a); break;
    case ALM_EVT_WAV:       snprintf(a, sizeof a, "%d,%u,%u", e->slot, e->cnt, e->target); send("WAV", a); break;
    }
}

/* ---- command handling ------------------------------------------------- */

static void handle(const link_msg_t *msg)
{
    char args[LINK_MAX_ARGS];
    strncpy(args, msg->args, sizeof args - 1); args[sizeof args - 1] = '\0';
    char *f[6]; int nf = split(args, f, 6);

    if (!strcmp(msg->cmd, "PNG")) { ack("PNG"); return; }

    if (!strcmp(msg->cmd, "TIM")) {               /* YYMMDDhhmmss,w */
        rtc_time_t t;
        if (nf < 2 || strlen(f[0]) != 12 ||
            !two(f[0] + 0, &t.year) || !two(f[0] + 2, &t.mon) ||
            !two(f[0] + 4, &t.day)  || !two(f[0] + 6, &t.hh)  ||
            !two(f[0] + 8, &t.mm)   || !two(f[0] + 10, &t.ss)) { nak("TIM", "ARG"); return; }
        t.wday = (uint8_t)atoi(f[1]);
        if (!ds1302_set_time(&t)) { nak("TIM", "ARG"); return; }
        ds1302_get_time(&g_now);
        ack("TIM");
        return;
    }

    if (!strcmp(msg->cmd, "ALM")) {               /* slot,hhmmss,N,DD */
        if (nf < 4) { nak("ALM", "ARG"); return; }
        int slot = atoi(f[0]);
        if (slot < 0 || slot >= ALARM_SLOTS) { nak("ALM", "SLOT"); return; }
        alarm_cfg_t c;
        int dd = hexb(f[3]);
        if (strlen(f[1]) != 6 || !two(f[1], &c.hh) || !two(f[1] + 2, &c.mm) ||
            !two(f[1] + 4, &c.ss) || dd < 0) { nak("ALM", "ARG"); return; }
        c.waves = (uint8_t)atoi(f[2]);
        c.days  = (uint8_t)dd;
        c.armed = true;
        if (!alarm_arm((uint8_t)slot, &c)) { nak("ALM", "ARG"); return; }
        ack("ALM");
        return;
    }

    if (!strcmp(msg->cmd, "CAN")) {               /* slot | T */
        if (nf >= 1 && (f[0][0] == 'T')) { alarm_cancel_test(); ack("CAN"); return; }
        int slot = atoi(f[0]);
        if (slot < 0 || slot >= ALARM_SLOTS) { nak("CAN", "SLOT"); return; }
        alarm_cancel((uint8_t)slot);
        ack("CAN");
        return;
    }

    if (!strcmp(msg->cmd, "CLR")) {
        if (alarm_clear_all()) ack("CLR"); else nak("CLR", "BUSY");
        return;
    }

    if (!strcmp(msg->cmd, "TST")) {               /* N */
        int n = nf >= 1 ? atoi(f[0]) : 1;
        if (n < 1 || n > 20) { nak("TST", "ARG"); return; }
        alarm_force_ring((uint8_t)n);
        ack("TST");
        return;
    }

    nak(msg->cmd, "ARG");
}

/* ---- heartbeat -------------------------------------------------------- */

static void send_sta(void)
{
    static const char *names[] = { "IDLE", "ARMED", "RINGING", "DISMISSED" };
    int8_t rs = alarm_ringing_slot();
    char rsb[5];
    if (rs == -1) strcpy(rsb, "-");
    else if (rs == -2) strcpy(rsb, "T");
    else snprintf(rsb, sizeof rsb, "%d", rs);

    char a[LINK_MAX_ARGS];
    snprintf(a, sizeof a, "%s,%02u%02u%02u,%s,%u,%u",
             names[alarm_state()], g_now.hh, g_now.mm, g_now.ss,
             rsb, alarm_ring_waves(), alarm_ring_target());
    send("STA", a);
}

/* ---- button (B1 / PC13 EXTI falling) ---------------------------------- */

void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    if (pin == B1_Pin) btn_flag = 1;
}

static void on_button(void)
{
    int8_t rs = alarm_ringing_slot();
    if (rs == -2)      alarm_cancel_test();
    else if (rs >= 0)  alarm_cancel((uint8_t)rs);
    else               alarm_force_ring(3);        /* local demo ring */
}

/* ---- entry points ----------------------------------------------------- */

void app_setup(void)
{
    ds1302_init();
    hcsr04_init();
    melody_init(&htim3, TIM_CHANNEL_1);
    wave_init(NULL);                               /* design defaults */
    alarm_set_event_cb(on_alarm_evt);
    alarm_init();
    uart_link_init(&huart1);
    ds1302_get_time(&g_now);
    last_rtc_ms = last_sta_ms = HAL_GetTick();
}

void app_loop(void)
{
    uint32_t now_ms = HAL_GetTick();

    link_msg_t msg;
    while (uart_link_poll(&msg)) handle(&msg);

    /* HC-SR04: ping ~every 60 ms (a read blocks up to ~38 ms); a hand counts
       as "present" when it is within 20 cm. */
    static uint32_t last_ping;
    static bool hand;
    if (now_ms - last_ping >= 60) {
        last_ping = now_ms;
        uint32_t cm = hcsr04_read_cm();
        hand = (cm > 0 && cm <= 20);
    }
    wave_event_t ev = wave_update(hand, now_ms);

    if (now_ms - last_rtc_ms >= 250) { last_rtc_ms = now_ms; ds1302_get_time(&g_now); }

    alarm_tick(&g_now, ev, now_ms);                /* idempotent each call */
    melody_tick(now_ms);

    HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin,
                      alarm_state() == ALM_RINGING ? GPIO_PIN_SET : GPIO_PIN_RESET);

    if (btn_flag) { btn_flag = 0; on_button(); }

    if (now_ms - last_sta_ms >= 5000) { last_sta_ms = now_ms; send_sta(); }
}
