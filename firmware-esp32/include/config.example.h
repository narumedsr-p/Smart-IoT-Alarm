#pragma once

// Wi-Fi credentials
#define WIFI_SSID           "YOUR_WIFI_SSID"
#define WIFI_PASS           "YOUR_WIFI_PASSWORD"

// NETPIE 2020 device credentials (from NETPIE Console -> Device)
// MQTT Client ID = NETPIE_CLIENT_ID
// MQTT Username  = NETPIE_TOKEN
// MQTT Password  = NETPIE_SECRET
#define NETPIE_CLIENT_ID    "YOUR_NETPIE_CLIENT_ID"
#define NETPIE_TOKEN        "YOUR_NETPIE_TOKEN"
#define NETPIE_SECRET       "YOUR_NETPIE_SECRET"

// NETPIE MQTT broker
#define NETPIE_MQTT_HOST    "mqtt.netpie.io"
#define NETPIE_MQTT_PORT    1883

// NTP configuration (Thailand UTC+7)
#define NTP_GMT_OFFSET_SEC  25200
#define NTP_DAYLIGHT_OFFSET 0
#define NTP_SERVER_1        "pool.ntp.org"
#define NTP_SERVER_2        "time.nist.gov"
