#include <Arduino.h>

#include "cloud_client.h"
#include "wifimgr.h"

void setup(void) {
    Serial.begin(115200);
    delay(500);
    Serial.println();
    Serial.println("=== Smart Alarm ESP32-S3 (Minimal Cloud Bridge) ===");

    wifimgr_init();
    cloud_client_init();
}

void loop(void) {
    wifimgr_tick();
    cloud_client_tick();
    delay(10);
}
