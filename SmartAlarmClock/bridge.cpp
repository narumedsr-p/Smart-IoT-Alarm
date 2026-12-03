#include "bridge.h"
#include "cloud_client.h"
#include "link_protocol.h"
#include "wifimgr.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace {

constexpr size_t BRIDGE_TX_QUEUE_SIZE = 16;

struct BridgeTxItem {
    link_msg_t msg;
    bool       from_resync;
};

link_parser_t rxParser;
link_tx_ctx_t txCtx;

BridgeTxItem txQueue[BRIDGE_TX_QUEUE_SIZE];
size_t txHead  = 0;
size_t txTail  = 0;
size_t txCount = 0;

bool         hasInFlight = false;
BridgeTxItem activeItem  = {};

bool initialTimSent = false;
uint32_t lastTimSyncMs = 0;

bool resyncPending            = false;
bool resyncDeferred           = false;
bool hasCompletedInitialResync = false;

CloudDesiredAlarm lastDesiredAlarms[CLOUD_ALARM_SLOTS] = {};
bool    seenTestRing   = false;
int64_t lastTestRing   = 0;
bool    seenTestCancel = false;
int64_t lastTestCancel = 0;

char   latestRtcHms[9] = "";
bool   hasLatestRtcHms = false;

/* ---- Helpers ----------------------------------------------------------- */

void formatHmsFields(char *out, size_t cap, uint8_t hh, uint8_t mm, uint8_t ss) {
    if (out == nullptr || cap < 9) {
        return;
    }
    const uint8_t h = hh % 24U;
    const uint8_t m = mm % 60U;
    const uint8_t s = ss % 60U;
    out[0] = static_cast<char>('0' + (h / 10U));
    out[1] = static_cast<char>('0' + (h % 10U));
    out[2] = ':';
    out[3] = static_cast<char>('0' + (m / 10U));
    out[4] = static_cast<char>('0' + (m % 10U));
    out[5] = ':';
    out[6] = static_cast<char>('0' + (s / 10U));
    out[7] = static_cast<char>('0' + (s % 10U));
    out[8] = '\0';
}

bool getLocalTm(struct tm &tmOut) {
    if (!wifimgr_has_valid_time()) {
        return false;
    }
    const time_t now = time(nullptr);
    localtime_r(&now, &tmOut);
    return (tmOut.tm_year >= 100 && tmOut.tm_year <= 199);
}

bool formatNtpHms(char *out, size_t cap) {
    struct tm tmNow;
    if (!getLocalTm(tmNow) || cap < 9) {
        return false;
    }
    formatHmsFields(out, cap,
                    static_cast<uint8_t>(tmNow.tm_hour),
                    static_cast<uint8_t>(tmNow.tm_min),
                    static_cast<uint8_t>(tmNow.tm_sec));
    return true;
}

bool parseHmsToFields(const char *hms, uint8_t &hh, uint8_t &mm, uint8_t &ss) {
    if (hms == nullptr || strlen(hms) != 8 || hms[2] != ':' || hms[5] != ':') {
        return false;
    }
    for (size_t i = 0; i < 8; ++i) {
        if (i == 2 || i == 5) {
            continue;
        }
        if (hms[i] < '0' || hms[i] > '9') {
            return false;
        }
    }
    const int h = (hms[0] - '0') * 10 + (hms[1] - '0');
    const int m = (hms[3] - '0') * 10 + (hms[4] - '0');
    const int s = (hms[6] - '0') * 10 + (hms[7] - '0');
    if (h > 23 || m > 59 || s > 59) {
        return false;
    }
    hh = static_cast<uint8_t>(h);
    mm = static_cast<uint8_t>(m);
    ss = static_cast<uint8_t>(s);
    return true;
}

CloudDeviceState mapLinkState(link_state_t st) {
    switch (st) {
        case LINK_STATE_IDLE:      return CloudDeviceState::IDLE;
        case LINK_STATE_ARMED:     return CloudDeviceState::ARMED;
        case LINK_STATE_RINGING:   return CloudDeviceState::RINGING;
        case LINK_STATE_DISMISSED: return CloudDeviceState::DISMISSED;
        default:                   return CloudDeviceState::IDLE;
    }
}

bool anyAlarmSlotArmed(void) {
    for (uint8_t s = 0; s < CLOUD_ALARM_SLOTS; ++s) {
        if (lastDesiredAlarms[s].has_armed && lastDesiredAlarms[s].armed) {
            return true;
        }
    }
    return false;
}

const char *fallbackHms(char *buf, size_t cap) {
    if (hasLatestRtcHms) {
        return latestRtcHms;
    }
    if (formatNtpHms(buf, cap)) {
        return buf;
    }
    return "00:00:00";
}

/* ---- FIFO TX queue (no dynamic allocation) ----------------------------- */

bool enqueueCmd(const link_msg_t &msg, bool fromResync) {
    if (txCount >= BRIDGE_TX_QUEUE_SIZE) {
        Serial.printf("[Bridge] TX queue full (%u) — dropping %s\n",
                      static_cast<unsigned>(BRIDGE_TX_QUEUE_SIZE),
                      link_cmd_str(msg.cmd));
        return false;
    }
    txQueue[txTail].msg = msg;
    txQueue[txTail].from_resync = fromResync;
    txTail = (txTail + 1U) % BRIDGE_TX_QUEUE_SIZE;
    txCount++;
    return true;
}

bool dequeueCmd(BridgeTxItem &out) {
    if (txCount == 0) {
        return false;
    }
    out = txQueue[txHead];
    txHead = (txHead + 1U) % BRIDGE_TX_QUEUE_SIZE;
    txCount--;
    return true;
}

void purgeResyncFromQueue(void) {
    if (txCount == 0) {
        return;
    }
    BridgeTxItem kept[BRIDGE_TX_QUEUE_SIZE];
    size_t keptCount = 0;

    for (size_t i = 0; i < txCount; ++i) {
        const size_t idx = (txHead + i) % BRIDGE_TX_QUEUE_SIZE;
        if (!txQueue[idx].from_resync) {
            kept[keptCount++] = txQueue[idx];
        }
    }

    for (size_t i = 0; i < keptCount; ++i) {
        txQueue[i] = kept[i];
    }
    txHead = 0;
    txTail = keptCount % BRIDGE_TX_QUEUE_SIZE;
    txCount = keptCount;
}

void sendFrameToUart(const char *frame, size_t len, bool isRetry, uint8_t retryNum) {
    if (frame == nullptr || len == 0) {
        return;
    }
    Serial1.write(reinterpret_cast<const uint8_t *>(frame), len);

    size_t printLen = len;
    while (printLen > 0 && (frame[printLen - 1] == '\n' || frame[printLen - 1] == '\r')) {
        printLen--;
    }
    if (isRetry) {
        Serial.printf("[Bridge UART] >>> (retry #%u) %.*s\n",
                      static_cast<unsigned>(retryNum),
                      static_cast<int>(printLen), frame);
    } else {
        Serial.printf("[Bridge UART] >>> %.*s\n",
                      static_cast<int>(printLen), frame);
    }
}

void startNextTxIfIdle(uint32_t nowMs) {
    while (!hasInFlight && txCount > 0) {
        BridgeTxItem next;
        if (!dequeueCmd(next)) {
            return;
        }
        const link_status_t st = link_tx_start(&txCtx, &next.msg, nowMs);
        if (st != LINK_OK) {
            Serial.printf("[Bridge] Failed to start %s (%s)\n",
                          link_cmd_str(next.msg.cmd), link_status_str(st));
            continue;
        }
        activeItem = next;
        hasInFlight = true;

        size_t flen = 0;
        const char *frame = link_tx_frame(&txCtx, &flen);
        sendFrameToUart(frame, flen, false, 0);
    }
}

/* ---- Command constructors ---------------------------------------------- */

bool enqueueTimeSync(void) {
    struct tm tmNow;
    if (!getLocalTm(tmNow)) {
        return false;
    }
    link_msg_t msg = {};
    msg.cmd = LINK_CMD_TIM;
    msg.data.tim.year    = static_cast<uint8_t>((tmNow.tm_year + 1900) - 2000);
    msg.data.tim.month   = static_cast<uint8_t>(tmNow.tm_mon + 1);
    msg.data.tim.day     = static_cast<uint8_t>(tmNow.tm_mday);
    msg.data.tim.hour    = static_cast<uint8_t>(tmNow.tm_hour);
    msg.data.tim.min     = static_cast<uint8_t>(tmNow.tm_min);
    msg.data.tim.sec     = static_cast<uint8_t>(tmNow.tm_sec);
    msg.data.tim.weekday = (tmNow.tm_wday == 0) ? 7 : static_cast<uint8_t>(tmNow.tm_wday);
    return enqueueCmd(msg, false);
}

bool enqueueAlarmCmd(uint8_t slot, const CloudDesiredAlarm &alarm, bool fromResync) {
    uint8_t hh = 0, mm = 0, ss = 0;
    if (slot >= CLOUD_ALARM_SLOTS || !parseHmsToFields(alarm.time, hh, mm, ss)) {
        Serial.printf("[Bridge] Invalid alarm time for slot %u — skipping $ALM\n",
                      static_cast<unsigned>(slot));
        return false;
    }
    link_msg_t msg = {};
    msg.cmd = LINK_CMD_ALM;
    msg.data.alm.slot  = slot;
    msg.data.alm.hour  = hh;
    msg.data.alm.min   = mm;
    msg.data.alm.sec   = ss;
    msg.data.alm.waves = alarm.wave_target;
    msg.data.alm.days  = alarm.days;
    return enqueueCmd(msg, fromResync);
}

bool enqueueCancelCmd(int8_t slot, bool fromResync) {
    link_msg_t msg = {};
    msg.cmd = LINK_CMD_CAN;
    msg.data.can.slot = slot;
    return enqueueCmd(msg, fromResync);
}

/* ---- Cloud -> STM32 resync & diff -------------------------------------- */

void performResync(void) {
    char nowHms[9];
    if (!formatNtpHms(nowHms, sizeof(nowHms))) {
        resyncPending = true;
        return;
    }

    purgeResyncFromQueue();
    resyncDeferred = false;

    link_msg_t clr = {};
    clr.cmd = LINK_CMD_CLR;
    enqueueCmd(clr, true);

    const CloudDesiredState &d = cloud_client_desired();
    Serial.printf("[Bridge] Running resync (NTP local=%s)\n", nowHms);

    for (uint8_t slot = 0; slot < CLOUD_ALARM_SLOTS; ++slot) {
        lastDesiredAlarms[slot] = d.alarms[slot];

        if (!d.alarms[slot].has_config || !d.alarms[slot].armed) {
            continue;
        }

        // One-shot exception: skip $ALM if days==0 and scheduled time already passed today.
        if (d.alarms[slot].days == 0 && strcmp(d.alarms[slot].time, nowHms) <= 0) {
            Serial.printf("[Bridge] Resync slot %u: overdue one-shot (%s <= %s) -> disarming in cloud\n",
                          static_cast<unsigned>(slot), d.alarms[slot].time, nowHms);
            cloud_client_disarm_oneshot(slot, true);
            lastDesiredAlarms[slot].armed = false;
            lastDesiredAlarms[slot].has_armed = true;
        } else {
            enqueueAlarmCmd(slot, d.alarms[slot], true);
        }
    }

    hasCompletedInitialResync = true;
}

void onDesiredReceived(const CloudDesiredState &desired, bool isSnapshot) {
    if (isSnapshot) {
        seenTestRing   = desired.has_test_ring;
        lastTestRing   = desired.test_ring;
        seenTestCancel = desired.has_test_cancel;
        lastTestCancel = desired.test_cancel;
        resyncPending  = true;
        resyncDeferred = false;
        Serial.println("[Bridge] Cloud snapshot received — resync queued.");
        return;
    }

    // Do not interleave incremental diffs while initial/reconnect resync is awaiting NTP.
    if (!hasCompletedInitialResync || resyncPending) {
        return;
    }

    for (uint8_t slot = 0; slot < CLOUD_ALARM_SLOTS; ++slot) {
        const CloudDesiredAlarm &cur  = desired.alarms[slot];
        const CloudDesiredAlarm &prev = lastDesiredAlarms[slot];

        if (cur.has_config && cur.armed) {
            const bool changed = !prev.has_config ||
                                 !prev.armed ||
                                 strcmp(cur.time, prev.time) != 0 ||
                                 cur.days != prev.days ||
                                 cur.wave_target != prev.wave_target;
            if (changed) {
                enqueueAlarmCmd(slot, cur, false);
            }
        } else if (cur.has_armed && !cur.armed && prev.has_armed && prev.armed) {
            enqueueCancelCmd(static_cast<int8_t>(slot), false);
        }

        lastDesiredAlarms[slot] = cur;
    }

    if (desired.has_test_ring && (!seenTestRing || desired.test_ring != lastTestRing)) {
        seenTestRing = true;
        lastTestRing = desired.test_ring;

        uint8_t waves = desired.test_waves;
        if (waves < LINK_MIN_WAVES) {
            waves = LINK_MIN_WAVES;
        } else if (waves > LINK_MAX_WAVES) {
            waves = LINK_MAX_WAVES;
        }

        link_msg_t tst = {};
        tst.cmd = LINK_CMD_TST;
        tst.data.tst.waves = waves;
        enqueueCmd(tst, false);
    }

    if (desired.has_test_cancel && (!seenTestCancel || desired.test_cancel != lastTestCancel)) {
        seenTestCancel = true;
        lastTestCancel = desired.test_cancel;
        enqueueCancelCmd(LINK_SLOT_TEST, false);
    }
}

/* ---- STM32 -> Cloud & ACK/NAK handlers --------------------------------- */

void handleAckedCommand(const link_msg_t &sent) {
    switch (sent.cmd) {
        case LINK_CMD_TIM:
            Serial.println("[Bridge] ACK TIM — STM32 RTC synced.");
            break;

        case LINK_CMD_CLR:
            Serial.println("[Bridge] ACK CLR — STM32 slots cleared.");
            break;

        case LINK_CMD_ALM: {
            CloudReportedAlarm rep = {};
            formatHmsFields(rep.time, sizeof(rep.time),
                            sent.data.alm.hour, sent.data.alm.min, sent.data.alm.sec);
            rep.days        = sent.data.alm.days;
            rep.wave_target = sent.data.alm.waves;
            rep.armed       = true;
            cloud_client_publish_alarm_reported(sent.data.alm.slot, rep);
            break;
        }

        case LINK_CMD_CAN:
            if (sent.data.can.slot >= 0 && sent.data.can.slot < CLOUD_ALARM_SLOTS) {
                cloud_client_publish_alarm_armed(static_cast<uint8_t>(sent.data.can.slot), false);
            } else if (sent.data.can.slot == LINK_SLOT_TEST) {
                CloudStatusReport st = {};
                st.state = anyAlarmSlotArmed() ? CloudDeviceState::ARMED : CloudDeviceState::IDLE;
                if (hasLatestRtcHms) {
                    memcpy(st.rtc_time, latestRtcHms, sizeof(st.rtc_time));
                }
                st.ring_slot  = CLOUD_RING_SLOT_NONE;
                st.wave_count = 0;
                st.last_seen  = 0;
                cloud_client_publish_status(st);
            }
            break;

        case LINK_CMD_TST:
            cloud_client_publish_ringing(CLOUD_RING_SLOT_TEST, 0);
            break;

        case LINK_CMD_PNG:
            Serial.println("[Bridge] ACK PNG");
            break;

        default:
            break;
    }
}

void handleNakedCommand(const link_msg_t &sent, link_err_t err) {
    Serial.printf("[Bridge] NAK %s (%s) — leaving reported unchanged.\n",
                  link_cmd_str(sent.cmd), link_err_str(err));

    if (sent.cmd == LINK_CMD_CLR && err == LINK_ERR_BUSY) {
        purgeResyncFromQueue();
        resyncDeferred = true;
        Serial.println("[Bridge] CLR busy while ringing — resync deferred until dismiss/idle.");
    }
}

void handleUnsolicitedMsg(const link_msg_t &rx) {
    switch (rx.cmd) {
        case LINK_CMD_STA: {
            formatHmsFields(latestRtcHms, sizeof(latestRtcHms),
                            rx.data.sta.hour, rx.data.sta.min, rx.data.sta.sec);
            hasLatestRtcHms = true;

            int8_t ringSlot = CLOUD_RING_SLOT_NONE;
            if (rx.data.sta.ring_slot == LINK_SLOT_TEST) {
                ringSlot = CLOUD_RING_SLOT_TEST;
            } else if (rx.data.sta.ring_slot >= 0 && rx.data.sta.ring_slot < CLOUD_ALARM_SLOTS) {
                ringSlot = rx.data.sta.ring_slot;
            }

            CloudStatusReport st = {};
            st.state = mapLinkState(rx.data.sta.state);
            memcpy(st.rtc_time, latestRtcHms, sizeof(st.rtc_time));
            st.ring_slot  = ringSlot;
            st.wave_count = rx.data.sta.cnt;
            st.last_seen  = 0;
            cloud_client_publish_status(st);

            if (resyncDeferred &&
                rx.data.sta.state != LINK_STATE_RINGING &&
                rx.data.sta.ring_slot == LINK_SLOT_NONE) {
                resyncDeferred = false;
                Serial.println("[Bridge] Non-ringing STA received — running deferred resync.");
                performResync();
            }
            break;
        }

        case LINK_CMD_EVT:
            switch (rx.data.evt.type) {
                case LINK_EVT_RINGING:
                    cloud_client_publish_ringing(static_cast<int8_t>(rx.data.evt.slot), 0);
                    break;

                case LINK_EVT_DISMISSED:
                    cloud_client_publish_dismissed(
                        static_cast<int8_t>(rx.data.evt.slot),
                        rx.data.evt.sec
                    );
                    if (resyncDeferred) {
                        resyncDeferred = false;
                        Serial.println("[Bridge] DISMISSED received — running deferred resync.");
                        performResync();
                    }
                    break;

                case LINK_EVT_SKIPPED: {
                    char ntpBuf[9];
                    cloud_client_publish_skipped(rx.data.evt.slot,
                                                 fallbackHms(ntpBuf, sizeof(ntpBuf)));
                    break;
                }

                case LINK_EVT_DISARMED:
                    if (rx.data.evt.slot < CLOUD_ALARM_SLOTS) {
                        lastDesiredAlarms[rx.data.evt.slot].armed = false;
                        lastDesiredAlarms[rx.data.evt.slot].has_armed = true;
                    }
                    cloud_client_disarm_oneshot(rx.data.evt.slot, true);
                    break;

                default:
                    break;
            }
            break;

        case LINK_CMD_WAV:
            cloud_client_publish_wave_count(rx.data.wav.cnt);
            break;

        default:
            break;
    }
}

void handleRxMessage(const link_msg_t &rx) {
    if (hasInFlight && link_tx_handle_rx(&txCtx, &rx)) {
        const BridgeTxItem finished = activeItem;
        const link_tx_state_t txSt  = link_tx_state(&txCtx);
        hasInFlight = false;

        if (txSt == LINK_TX_ACKED) {
            handleAckedCommand(finished.msg);
        } else if (txSt == LINK_TX_NAKED) {
            handleNakedCommand(finished.msg, link_tx_nak_err(&txCtx));
        }
        return;
    }

    handleUnsolicitedMsg(rx);
}

} // namespace

void bridge_init(void) {
    link_parser_init(&rxParser);
    link_tx_init(&txCtx);

    txHead = 0;
    txTail = 0;
    txCount = 0;
    hasInFlight = false;
    initialTimSent = false;
    lastTimSyncMs = 0;
    resyncPending = false;
    resyncDeferred = false;
    hasCompletedInitialResync = false;
    memset(lastDesiredAlarms, 0, sizeof(lastDesiredAlarms));
    seenTestRing = false;
    lastTestRing = 0;
    seenTestCancel = false;
    lastTestCancel = 0;
    latestRtcHms[0] = '\0';
    hasLatestRtcHms = false;

    Serial1.begin(BRIDGE_UART_BAUD, SERIAL_8N1, BRIDGE_UART_RX_PIN, BRIDGE_UART_TX_PIN);
    cloud_client_set_desired_callback(onDesiredReceived);

    Serial.printf("[Bridge] UART Serial1 started (%lu 8N1, RX=GPIO%d, TX=GPIO%d)\n",
                  static_cast<unsigned long>(BRIDGE_UART_BAUD),
                  static_cast<int>(BRIDGE_UART_RX_PIN),
                  static_cast<int>(BRIDGE_UART_TX_PIN));
}

void bridge_tick(void) {
    const uint32_t nowMs = millis();

    // 1. Drain UART RX bytes through stream parser.
    while (Serial1.available() > 0) {
        const int ch = Serial1.read();
        if (ch < 0) {
            break;
        }
        link_msg_t rxMsg;
        link_status_t parseErr = LINK_OK;
        if (link_parser_feed(&rxParser, static_cast<uint8_t>(ch), &rxMsg, &parseErr)) {
            handleRxMessage(rxMsg);
        } else if (parseErr != LINK_OK) {
            Serial.printf("[Bridge UART] <<< invalid frame (%s)\n", link_status_str(parseErr));
        }
    }

    // 2. Advance TX ACK/retry timer if a command is in flight.
    if (hasInFlight) {
        const link_tx_event_t ev = link_tx_tick(&txCtx, nowMs);
        if (ev == LINK_TX_EVENT_SEND) {
            size_t flen = 0;
            const char *frame = link_tx_frame(&txCtx, &flen);
            sendFrameToUart(frame, flen, true, link_tx_retries(&txCtx));
        } else if (ev == LINK_TX_EVENT_TIMEOUT) {
            Serial.printf("[Bridge] TIMEOUT waiting ACK for %s — leaving reported unchanged.\n",
                          link_cmd_str(activeItem.msg.cmd));
            hasInFlight = false;
        }
    }

    // 3. Initial + periodic (1 h) NTP -> STM32 $TIM sync.
    if (wifimgr_has_valid_time()) {
        if (!initialTimSent || (nowMs - lastTimSyncMs >= BRIDGE_TIM_SYNC_INTERVAL_MS)) {
            if (enqueueTimeSync()) {
                initialTimSent = true;
                lastTimSyncMs = nowMs;
            }
        }

        // 4. Execute deferred boot/reconnect cloud resync once NTP clock is valid.
        if (resyncPending) {
            resyncPending = false;
            performResync();
        }
    }

    // 5. Transmit next queued command if UART TX is idle.
    startNextTxIfIdle(nowMs);
}
