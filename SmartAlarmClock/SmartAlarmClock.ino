#include <Arduino.h>

#include "bridge.h"
#include "cloud_client.h"
#include "wifimgr.h"

void setup(void) {
    Serial.begin(115200);
    delay(500);
    Serial.println();
    Serial.println("=== Smart Alarm ESP32-S3 (Cloud <-> UART Bridge) ===");

    wifimgr_init();
    cloud_client_init();
    cloud_client_set_auto_heartbeat(false);
    bridge_init();
}

void loop(void) {
    wifimgr_tick();
    cloud_client_tick();
    bridge_tick();
}
