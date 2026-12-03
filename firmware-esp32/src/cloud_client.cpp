#include "cloud_client.h"
#include "config.h"
#include "wifimgr.h"

#include <Arduino.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <stdio.h>
#include <string.h>

namespace {

constexpr const char *TOPIC_SHADOW_UPDATE = "@shadow/data/update";
constexpr const char *TOPIC_SHADOW_UPDATED = "@shadow/data/updated";
constexpr uint32_t MQTT_RECONNECT_INTERVAL_MS = 5000;
constexpr uint32_t HEARTBEAT_INTERVAL_MS = 5000;
constexpr uint16_t MQTT_BUFFER_BYTES = 2048;

WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);

bool configured = false;
bool hasAttemptedConnect = false;
bool waitingForNtpLogged = false;
bool firstHeartbeatSent = false;
uint32_t lastReconnectAttemptMs = 0;
uint32_t lastHeartbeatMs = 0;

void onMqttMessage(char *topic, byte *payload, unsigned int length) {
    Serial.printf("[MQTT] <<< %s (%u bytes):\n", topic, length);
    Serial.write(payload, length);
    Serial.println();
}

bool publishHeartbeat(void) {
    const uint32_t epoch = wifimgr_epoch();
    if (epoch == 0) {
        return false;
    }

    char json[96];
    snprintf(
        json,
        sizeof(json),
        "{\"data\":{\"reported\":{\"state\":\"IDLE\",\"last_seen\":%lu}}}",
        static_cast<unsigned long>(epoch)
    );

    const bool ok = mqttClient.publish(TOPIC_SHADOW_UPDATE, json);
    if (ok) {
        Serial.printf("[Cloud] >>> %s: %s\n", TOPIC_SHADOW_UPDATE, json);
    } else {
        Serial.printf("[Cloud] Heartbeat publish failed (mqtt state=%d)\n", mqttClient.state());
    }
    return ok;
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

    firstHeartbeatSent = false;
    return true;
}

} // namespace

void cloud_client_init(void) {
    if (strlen(NETPIE_CLIENT_ID) == 0 || strlen(NETPIE_TOKEN) == 0 || strlen(NETPIE_SECRET) == 0) {
        Serial.println("[Cloud] NETPIE credentials are incomplete in include/config.h — skipping MQTT.");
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
