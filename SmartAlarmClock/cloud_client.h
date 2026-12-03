#pragma once

#include <stdbool.h>
#include <stdint.h>

constexpr uint8_t CLOUD_ALARM_SLOTS    = 4;
constexpr int8_t  CLOUD_RING_SLOT_NONE = -1;
constexpr int8_t  CLOUD_RING_SLOT_TEST = -2;

enum class CloudDeviceState : uint8_t {
    IDLE = 0,
    ARMED,
    RINGING,
    DISMISSED
};

struct CloudDesiredAlarm {
    bool    has_config;       // true once time, days, wave_target, and armed are all populated
    bool    has_time;
    bool    has_days;
    bool    has_wave_target;
    bool    has_armed;
    char    time[9];          // "HH:MM:SS" + NUL
    uint8_t days;             // 0..127 (bit0=Mon .. bit6=Sun, 0=one-shot)
    uint8_t wave_target;      // 1..20
    bool    armed;
};

struct CloudDesiredState {
    CloudDesiredAlarm alarms[CLOUD_ALARM_SLOTS];
    bool    has_test_ring;
    int64_t test_ring;        // nonce (int64_t supports Date.now() ms timestamps)
    bool    has_test_waves;
    uint8_t test_waves;       // 1..20 (defaults to 5 before first seen)
    bool    has_test_cancel;
    int64_t test_cancel;      // nonce (int64_t supports Date.now() ms timestamps)
};

struct CloudReportedAlarm {
    char    time[9];          // "HH:MM:SS"
    uint8_t days;             // 0..127
    uint8_t wave_target;      // 1..20
    bool    armed;
};

struct CloudStatusReport {
    CloudDeviceState state;
    char             rtc_time[9]; // "HH:MM:SS" (pass "" to omit)
    int8_t           ring_slot;   // 0..3, CLOUD_RING_SLOT_NONE (-1), CLOUD_RING_SLOT_TEST (-2)
    uint8_t          wave_count;  // 0..20
    uint32_t         last_seen;   // epoch seconds (0 -> auto-filled from wifimgr_epoch() if valid)
};

typedef void (*cloud_desired_cb_t)(const CloudDesiredState &desired, bool is_snapshot);

void cloud_client_init(void);
void cloud_client_tick(void);
bool cloud_client_is_connected(void);

// Desired shadow state & callback (snapshot on @shadow/data/get/response, delta on @shadow/data/updated)
void cloud_client_set_desired_callback(cloud_desired_cb_t cb);
const CloudDesiredState &cloud_client_desired(void);
bool cloud_client_has_snapshot(void);

// Controls the standalone 5 s IDLE + last_seen fallback heartbeat (default: true).
// Task T2.4 sets this to false once bridge.cpp reports live STM32 status.
void cloud_client_set_auto_heartbeat(bool enabled);

// Publish helpers -> @shadow/data/update ({"data": ...})
bool cloud_client_publish_alarm_reported(uint8_t slot, const CloudReportedAlarm &alarm);
bool cloud_client_publish_alarm_armed(uint8_t slot, bool armed);
bool cloud_client_publish_status(const CloudStatusReport &status);
bool cloud_client_publish_ringing(int8_t ring_slot, uint8_t wave_count);
bool cloud_client_publish_wave_count(uint8_t wave_count);
bool cloud_client_publish_dismissed(int8_t slot, uint32_t sec);
bool cloud_client_publish_skipped(uint8_t slot, const char *at_hhmmss);

// One-shot exception: writes data.desired.alarms.<slot>.armed = false (and optionally reported)
bool cloud_client_disarm_oneshot(uint8_t slot, bool also_update_reported = true);
