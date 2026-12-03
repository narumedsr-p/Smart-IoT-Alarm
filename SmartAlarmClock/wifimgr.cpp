#include "wifimgr.h"
#include "config.h"

#include <Arduino.h>
#include <WiFi.h>
#include <string.h>
#include <time.h>

namespace {

constexpr uint32_t WIFI_RECONNECT_INTERVAL_MS = 10000;
constexpr time_t MIN_VALID_EPOCH = 1700000000; // sanity floor to detect synced NTP

bool configured = false;
bool wasConnected = false;
bool ntpStarted = false;
bool ntpLogged = false;
uint32_t lastReconnectAttemptMs = 0;

} // namespace

void wifimgr_init(void) {
    if (strlen(WIFI_SSID) == 0) {
        Serial.println("[WiFi] WIFI_SSID is empty in include/config.h — skipping Wi-Fi.");
        configured = false;
        return;
    }

    configured = true;
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    Serial.printf("[WiFi] Connecting to \"%s\"...\n", WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    lastReconnectAttemptMs = millis();
}

void wifimgr_tick(void) {
    if (!configured) {
        return;
    }

    const bool connected = (WiFi.status() == WL_CONNECTED);

    if (connected && !wasConnected) {
        wasConnected = true;
        Serial.print("[WiFi] Connected! IP: ");
        Serial.println(WiFi.localIP());

        if (!ntpStarted) {
            configTime(NTP_GMT_OFFSET_SEC, NTP_DAYLIGHT_OFFSET, NTP_SERVER_1, NTP_SERVER_2);
            ntpStarted = true;
            Serial.println("[WiFi] NTP sync started...");
        }
    } else if (!connected && wasConnected) {
        wasConnected = false;
        Serial.println("[WiFi] Disconnected from Wi-Fi.");
        lastReconnectAttemptMs = millis();
    }

    if (!connected && (millis() - lastReconnectAttemptMs >= WIFI_RECONNECT_INTERVAL_MS)) {
        lastReconnectAttemptMs = millis();
        Serial.println("[WiFi] Retrying Wi-Fi connection...");
        WiFi.disconnect();
        WiFi.begin(WIFI_SSID, WIFI_PASS);
    }

    if (connected && !ntpLogged && wifimgr_has_valid_time()) {
        ntpLogged = true;
        const time_t now = time(nullptr);
        struct tm tmInfo;
        localtime_r(&now, &tmInfo);
        Serial.printf(
            "[WiFi] NTP synced: %04d-%02d-%02d %02d:%02d:%02d (epoch=%lu)\n",
            tmInfo.tm_year + 1900,
            tmInfo.tm_mon + 1,
            tmInfo.tm_mday,
            tmInfo.tm_hour,
            tmInfo.tm_min,
            tmInfo.tm_sec,
            static_cast<unsigned long>(now)
        );
    }
}

bool wifimgr_is_connected(void) {
    return WiFi.status() == WL_CONNECTED;
}

bool wifimgr_has_valid_time(void) {
    return time(nullptr) >= MIN_VALID_EPOCH;
}

uint32_t wifimgr_epoch(void) {
    const time_t now = time(nullptr);
    return (now >= MIN_VALID_EPOCH) ? static_cast<uint32_t>(now) : 0;
}
