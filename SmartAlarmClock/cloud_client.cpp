#include "cloud_client.h"
#include "config.h"
#include "wifimgr.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <stdio.h>
#include <string.h>

namespace {

constexpr const char *TOPIC_SHADOW_UPDATE       = "@shadow/data/update";
constexpr const char *TOPIC_SHADOW_GET          = "@shadow/data/get";
constexpr const char *TOPIC_SHADOW_GET_RESPONSE = "@shadow/data/get/response";
constexpr const char *TOPIC_SHADOW_UPDATED      = "@shadow/data/updated";

constexpr uint32_t MQTT_RECONNECT_INTERVAL_MS = 5000;
constexpr uint32_t HEARTBEAT_INTERVAL_MS      = 5000;
constexpr uint16_t MQTT_BUFFER_BYTES          = 4096;
constexpr size_t   TX_JSON_BUFFER_BYTES       = 512;

constexpr uint8_t DEFAULT_TEST_WAVES = 5;
constexpr uint8_t MAX_WAVE_TARGET    = 20;
constexpr uint8_t MAX_DAYS_MASK      = 0x7F;

WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);

bool configured = false;
bool hasAttemptedConnect = false;
bool waitingForNtpLogged = false;
bool firstHeartbeatSent = false;
bool autoHeartbeat = true;
bool hasSnapshot = false;
uint32_t lastReconnectAttemptMs = 0;
uint32_t lastHeartbeatMs = 0;

CloudDesiredState desiredState = {};
cloud_desired_cb_t desiredCallback = nullptr;

const char *deviceStateToStr(CloudDeviceState state) {
    switch (state) {
        case CloudDeviceState::IDLE:      return "IDLE";
        case CloudDeviceState::ARMED:     return "ARMED";
        case CloudDeviceState::RINGING:   return "RINGING";
        case CloudDeviceState::DISMISSED: return "DISMISSED";
        default:                          return "IDLE";
    }
}

bool isValidDigit(char c) {
    return c >= '0' && c <= '9';
}

bool isValidHms(const char *s) {
    if (s == nullptr || strlen(s) != 8) {
        return false;
    }
    if (!isValidDigit(s[0]) || !isValidDigit(s[1]) || s[2] != ':' ||
        !isValidDigit(s[3]) || !isValidDigit(s[4]) || s[5] != ':' ||
        !isValidDigit(s[6]) || !isValidDigit(s[7])) {
        return false;
    }
    const int hh = (s[0] - '0') * 10 + (s[1] - '0');
    const int mm = (s[3] - '0') * 10 + (s[4] - '0');
    const int ss = (s[6] - '0') * 10 + (s[7] - '0');
    return hh >= 0 && hh <= 23 && mm >= 0 && mm <= 59 && ss >= 0 && ss <= 59;
}

bool isValidRingSlot(int8_t slot) {
    return (slot >= 0 && slot < CLOUD_ALARM_SLOTS) ||
           slot == CLOUD_RING_SLOT_NONE ||
           slot == CLOUD_RING_SLOT_TEST;
}

void resetDesiredState(CloudDesiredState &state) {
    memset(&state, 0, sizeof(state));
    state.test_waves = DEFAULT_TEST_WAVES;
}

void parseDesiredAlarmSlot(uint8_t slot, JsonObjectConst slotObj) {
    CloudDesiredAlarm &alarm = desiredState.alarms[slot];
    bool anyField = false;

    if (slotObj["time"].is<const char *>()) {
        const char *timeStr = slotObj["time"].as<const char *>();
        if (isValidHms(timeStr)) {
            memcpy(alarm.time, timeStr, 9);
            alarm.has_time = true;
            anyField = true;
        } else {
            Serial.printf("[Cloud] Ignoring invalid desired.alarms.%u.time\n", slot);
        }
    }

    if (slotObj["days"].is<int>()) {
        const int days = slotObj["days"].as<int>();
        if (days >= 0 && days <= MAX_DAYS_MASK) {
            alarm.days = static_cast<uint8_t>(days);
            alarm.has_days = true;
            anyField = true;
        } else {
            Serial.printf("[Cloud] Ignoring out-of-range desired.alarms.%u.days=%d\n", slot, days);
        }
    }

    if (slotObj["wave_target"].is<int>()) {
        const int waves = slotObj["wave_target"].as<int>();
        if (waves >= 1 && waves <= MAX_WAVE_TARGET) {
            alarm.wave_target = static_cast<uint8_t>(waves);
            alarm.has_wave_target = true;
            anyField = true;
        } else {
            Serial.printf("[Cloud] Ignoring out-of-range desired.alarms.%u.wave_target=%d\n", slot, waves);
        }
    }

    if (slotObj["armed"].is<bool>()) {
        alarm.armed = slotObj["armed"].as<bool>();
        alarm.has_armed = true;
        anyField = true;
    }

    // Explicitly ignore dashboard-only fields (`label`, `exists`).
    alarm.has_config = alarm.has_time && alarm.has_days &&
                       alarm.has_wave_target && alarm.has_armed;

    if (anyField) {
        Serial.printf(
            "[Cloud] desired.alarms.%u: time=%s days=%u waves=%u armed=%s (complete=%s)\n",
            slot,
            alarm.has_time ? alarm.time : "--:--:--",
            static_cast<unsigned>(alarm.days),
            static_cast<unsigned>(alarm.wave_target),
            alarm.has_armed ? (alarm.armed ? "true" : "false") : "unset",
            alarm.has_config ? "yes" : "no"
        );
    }
}

void parseDesiredObject(JsonObjectConst desiredObj) {
    JsonObjectConst alarmsObj = desiredObj["alarms"].as<JsonObjectConst>();
    if (!alarmsObj.isNull()) {
        for (uint8_t slot = 0; slot < CLOUD_ALARM_SLOTS; ++slot) {
            char slotKey[2] = { static_cast<char>('0' + slot), '\0' };
            JsonObjectConst slotObj = alarmsObj[slotKey].as<JsonObjectConst>();
            if (!slotObj.isNull()) {
                parseDesiredAlarmSlot(slot, slotObj);
            }
        }
    }

    if (desiredObj["test_ring"].is<int64_t>()) {
        desiredState.test_ring = desiredObj["test_ring"].as<int64_t>();
        desiredState.has_test_ring = true;
        Serial.printf("[Cloud] desired.test_ring=%lld\n",
                      static_cast<long long>(desiredState.test_ring));
    }

    if (desiredObj["test_waves"].is<int>()) {
        const int waves = desiredObj["test_waves"].as<int>();
        if (waves >= 1 && waves <= MAX_WAVE_TARGET) {
            desiredState.test_waves = static_cast<uint8_t>(waves);
            desiredState.has_test_waves = true;
            Serial.printf("[Cloud] desired.test_waves=%u\n",
                          static_cast<unsigned>(desiredState.test_waves));
        } else {
            Serial.printf("[Cloud] Ignoring out-of-range desired.test_waves=%d\n", waves);
        }
    }

    if (desiredObj["test_cancel"].is<int64_t>()) {
        desiredState.test_cancel = desiredObj["test_cancel"].as<int64_t>();
        desiredState.has_test_cancel = true;
        Serial.printf("[Cloud] desired.test_cancel=%lld\n",
                      static_cast<long long>(desiredState.test_cancel));
    }
}

void onMqttMessage(char *topic, byte *payload, unsigned int length) {
    if (topic == nullptr || payload == nullptr) {
        return;
    }

    const bool isSnapshot = (strcmp(topic, TOPIC_SHADOW_GET_RESPONSE) == 0);
    const bool isDelta    = (strcmp(topic, TOPIC_SHADOW_UPDATED) == 0);
    if (!isSnapshot && !isDelta) {
        return;
    }

    JsonDocument doc;
    const DeserializationError err = deserializeJson(doc, payload, length);
    if (err) {
        Serial.printf("[Cloud] JSON parse failed on %s (%u bytes): %s\n",
                      topic, length, err.c_str());
        return;
    }

    JsonObjectConst dataObj;
    if (doc["data"].is<JsonObjectConst>()) {
        dataObj = doc["data"].as<JsonObjectConst>();
    } else if (doc["data"].isNull() && doc["desired"].is<JsonObjectConst>()) {
        dataObj = doc.as<JsonObjectConst>();
    }

    JsonObjectConst desiredObj = !dataObj.isNull()
        ? dataObj["desired"].as<JsonObjectConst>()
        : JsonObjectConst();

    if (!isSnapshot && desiredObj.isNull()) {
        // Ignore reported-only echoes published by this device on @shadow/data/updated.
        return;
    }

    if (isSnapshot) {
        resetDesiredState(desiredState);
        hasSnapshot = true;
        Serial.printf("[Cloud] <<< %s (%u bytes, snapshot)\n", topic, length);
    } else {
        Serial.printf("[Cloud] <<< %s (%u bytes, delta)\n", topic, length);
    }

    if (!desiredObj.isNull()) {
        parseDesiredObject(desiredObj);
    } else if (isSnapshot) {
        Serial.println("[Cloud] Snapshot has empty desired object (fresh shadow).");
    }

    if (desiredCallback != nullptr) {
        desiredCallback(desiredState, isSnapshot);
    }
}

bool publishJsonDoc(const JsonDocument &doc, const char *label) {
    if (!mqttClient.connected()) {
        Serial.printf("[Cloud] Cannot publish %s — MQTT disconnected.\n", label);
        return false;
    }

    if (doc.overflowed()) {
        Serial.printf("[Cloud] JSON document overflowed for %s.\n", label);
        return false;
    }

    char payload[TX_JSON_BUFFER_BYTES];
    const size_t len = serializeJson(doc, payload, sizeof(payload));
    if (len == 0 || len >= sizeof(payload)) {
        Serial.printf("[Cloud] JSON serialization exceeded buffer (%u bytes) for %s.\n",
                      static_cast<unsigned>(sizeof(payload)), label);
        return false;
    }

    const bool ok = mqttClient.publish(
        TOPIC_SHADOW_UPDATE,
        reinterpret_cast<const uint8_t *>(payload),
        static_cast<unsigned int>(len)
    );
    if (ok) {
        Serial.printf("[Cloud] >>> %s (%s): %s\n", TOPIC_SHADOW_UPDATE, label, payload);
    } else {
        Serial.printf("[Cloud] Publish %s failed (mqtt state=%d)\n", label, mqttClient.state());
    }
    return ok;
}

bool publishHeartbeat(void) {
    const uint32_t epoch = wifimgr_epoch();
    if (epoch == 0) {
        return false;
    }

    JsonDocument doc;
    JsonObject reported = doc["data"]["reported"].to<JsonObject>();
    reported["state"] = "IDLE";
    reported["last_seen"] = epoch;
    return publishJsonDoc(doc, "heartbeat");
}

bool tryReconnect(void) {
    Serial.printf(
        "[Cloud] Connecting to %s:%d as %s...\n",
        NETPIE_MQTT_HOST,
        NETPIE_MQTT_PORT,
        NETPIE_CLIENT_ID
    );

    if (!mqttClient.connect(NETPIE_CLIENT_ID, NETPIE_TOKEN, NETPIE_SECRET)) {
        Serial.printf("[Cloud] MQTT connect failed, rc=%d (retry in 5s)\n", mqttClient.state());
        return false;
    }

    Serial.println("[Cloud] Connected to NETPIE MQTT.");

    if (mqttClient.subscribe(TOPIC_SHADOW_UPDATED)) {
        Serial.printf("[Cloud] Subscribed to %s\n", TOPIC_SHADOW_UPDATED);
    } else {
        Serial.printf("[Cloud] Subscribe failed for %s\n", TOPIC_SHADOW_UPDATED);
    }

    if (mqttClient.subscribe(TOPIC_SHADOW_GET_RESPONSE)) {
        Serial.printf("[Cloud] Subscribed to %s\n", TOPIC_SHADOW_GET_RESPONSE);
    } else {
        Serial.printf("[Cloud] Subscribe failed for %s\n", TOPIC_SHADOW_GET_RESPONSE);
    }

    hasSnapshot = false;
    firstHeartbeatSent = false;

    if (mqttClient.publish(TOPIC_SHADOW_GET, "")) {
        Serial.printf("[Cloud] >>> %s (requested initial snapshot)\n", TOPIC_SHADOW_GET);
    } else {
        Serial.printf("[Cloud] Failed to publish %s\n", TOPIC_SHADOW_GET);
    }

    return true;
}

} // namespace

void cloud_client_init(void) {
    resetDesiredState(desiredState);
    hasSnapshot = false;

    if (strlen(NETPIE_CLIENT_ID) == 0 || strlen(NETPIE_TOKEN) == 0 || strlen(NETPIE_SECRET) == 0) {
        Serial.println("[Cloud] NETPIE credentials are incomplete in config.h — skipping MQTT.");
        configured = false;
        return;
    }

    configured = true;
    mqttClient.setServer(NETPIE_MQTT_HOST, NETPIE_MQTT_PORT);
    mqttClient.setBufferSize(MQTT_BUFFER_BYTES);
    mqttClient.setCallback(onMqttMessage);
}

void cloud_client_tick(void) {
    if (!configured || !wifimgr_is_connected()) {
        return;
    }

    const uint32_t now = millis();

    if (!mqttClient.connected()) {
        if (!hasAttemptedConnect || (now - lastReconnectAttemptMs >= MQTT_RECONNECT_INTERVAL_MS)) {
            hasAttemptedConnect = true;
            lastReconnectAttemptMs = now;
            if (!tryReconnect()) {
                return;
            }
        } else {
            return;
        }
    }

    mqttClient.loop();

    if (!autoHeartbeat) {
        return;
    }

    if (!wifimgr_has_valid_time()) {
        if (!waitingForNtpLogged) {
            waitingForNtpLogged = true;
            Serial.println("[Cloud] Waiting for NTP sync before sending heartbeat...");
        }
        return;
    }

    waitingForNtpLogged = false;
    if (!firstHeartbeatSent || (now - lastHeartbeatMs >= HEARTBEAT_INTERVAL_MS)) {
        lastHeartbeatMs = now;
        if (publishHeartbeat()) {
            firstHeartbeatSent = true;
        }
    }
}

bool cloud_client_is_connected(void) {
    return mqttClient.connected();
}

void cloud_client_set_desired_callback(cloud_desired_cb_t cb) {
    desiredCallback = cb;
}

const CloudDesiredState &cloud_client_desired(void) {
    return desiredState;
}

bool cloud_client_has_snapshot(void) {
    return hasSnapshot;
}

void cloud_client_set_auto_heartbeat(bool enabled) {
    autoHeartbeat = enabled;
}

bool cloud_client_publish_alarm_reported(uint8_t slot, const CloudReportedAlarm &alarm) {
    if (slot >= CLOUD_ALARM_SLOTS ||
        !isValidHms(alarm.time) ||
        alarm.days > MAX_DAYS_MASK ||
        alarm.wave_target < 1 || alarm.wave_target > MAX_WAVE_TARGET) {
        return false;
    }

    char slotKey[2] = { static_cast<char>('0' + slot), '\0' };
    JsonDocument doc;
    JsonObject slotObj = doc["data"]["reported"]["alarms"][slotKey].to<JsonObject>();
    slotObj["time"] = alarm.time;
    slotObj["days"] = alarm.days;
    slotObj["wave_target"] = alarm.wave_target;
    slotObj["armed"] = alarm.armed;

    return publishJsonDoc(doc, "reported.alarm");
}

bool cloud_client_publish_alarm_armed(uint8_t slot, bool armed) {
    if (slot >= CLOUD_ALARM_SLOTS) {
        return false;
    }

    char slotKey[2] = { static_cast<char>('0' + slot), '\0' };
    JsonDocument doc;
    JsonObject slotObj = doc["data"]["reported"]["alarms"][slotKey].to<JsonObject>();
    slotObj["armed"] = armed;

    return publishJsonDoc(doc, "reported.alarm.armed");
}

bool cloud_client_publish_status(const CloudStatusReport &status) {
    if (!isValidRingSlot(status.ring_slot) || status.wave_count > MAX_WAVE_TARGET) {
        return false;
    }
    if (status.rtc_time[0] != '\0' && !isValidHms(status.rtc_time)) {
        return false;
    }

    JsonDocument doc;
    JsonObject reported = doc["data"]["reported"].to<JsonObject>();
    reported["state"] = deviceStateToStr(status.state);
    if (status.rtc_time[0] != '\0') {
        reported["rtc_time"] = status.rtc_time;
    }
    reported["ring_slot"] = status.ring_slot;
    reported["wave_count"] = status.wave_count;

    const uint32_t lastSeen = (status.last_seen != 0) ? status.last_seen : wifimgr_epoch();
    if (lastSeen != 0) {
        reported["last_seen"] = lastSeen;
    }

    return publishJsonDoc(doc, "reported.status");
}

bool cloud_client_publish_ringing(int8_t ring_slot, uint8_t wave_count) {
    if ((ring_slot != CLOUD_RING_SLOT_TEST && (ring_slot < 0 || ring_slot >= CLOUD_ALARM_SLOTS)) ||
        wave_count > MAX_WAVE_TARGET) {
        return false;
    }

    JsonDocument doc;
    JsonObject reported = doc["data"]["reported"].to<JsonObject>();
    reported["state"] = "RINGING";
    reported["ring_slot"] = ring_slot;
    reported["wave_count"] = wave_count;

    const uint32_t epoch = wifimgr_epoch();
    if (epoch != 0) {
        reported["last_seen"] = epoch;
    }

    return publishJsonDoc(doc, "reported.ringing");
}

bool cloud_client_publish_wave_count(uint8_t wave_count) {
    if (wave_count > MAX_WAVE_TARGET) {
        return false;
    }

    JsonDocument doc;
    JsonObject reported = doc["data"]["reported"].to<JsonObject>();
    reported["wave_count"] = wave_count;

    const uint32_t epoch = wifimgr_epoch();
    if (epoch != 0) {
        reported["last_seen"] = epoch;
    }

    return publishJsonDoc(doc, "reported.wave_count");
}

bool cloud_client_publish_dismissed(int8_t slot, uint32_t sec) {
    if (slot != CLOUD_RING_SLOT_TEST && (slot < 0 || slot >= CLOUD_ALARM_SLOTS)) {
        return false;
    }

    JsonDocument doc;
    JsonObject reported = doc["data"]["reported"].to<JsonObject>();
    reported["state"] = "DISMISSED";
    reported["ring_slot"] = CLOUD_RING_SLOT_NONE;
    reported["wave_count"] = 0;

    JsonObject lastDismiss = reported["last_dismiss"].to<JsonObject>();
    lastDismiss["slot"] = slot;
    lastDismiss["sec"] = sec;

    const uint32_t epoch = wifimgr_epoch();
    if (epoch != 0) {
        reported["last_seen"] = epoch;
    }

    return publishJsonDoc(doc, "reported.dismissed");
}

bool cloud_client_publish_skipped(uint8_t slot, const char *at_hhmmss) {
    if (slot >= CLOUD_ALARM_SLOTS || !isValidHms(at_hhmmss)) {
        return false;
    }

    JsonDocument doc;
    JsonObject reported = doc["data"]["reported"].to<JsonObject>();
    JsonObject lastSkipped = reported["last_skipped"].to<JsonObject>();
    lastSkipped["slot"] = slot;
    lastSkipped["at"] = at_hhmmss;

    const uint32_t epoch = wifimgr_epoch();
    if (epoch != 0) {
        reported["last_seen"] = epoch;
    }

    return publishJsonDoc(doc, "reported.skipped");
}

bool cloud_client_disarm_oneshot(uint8_t slot, bool also_update_reported) {
    if (slot >= CLOUD_ALARM_SLOTS) {
        return false;
    }

    char slotKey[2] = { static_cast<char>('0' + slot), '\0' };
    JsonDocument doc;
    JsonObject data = doc["data"].to<JsonObject>();
    data["desired"]["alarms"][slotKey]["armed"] = false;
    if (also_update_reported) {
        data["reported"]["alarms"][slotKey]["armed"] = false;
    }

    const bool ok = publishJsonDoc(doc, "oneshot.disarm");
    if (ok) {
        desiredState.alarms[slot].armed = false;
        desiredState.alarms[slot].has_armed = true;
    }
    return ok;
}
