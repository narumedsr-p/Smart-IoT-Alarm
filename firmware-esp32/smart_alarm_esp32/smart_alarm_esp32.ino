/* smart_alarm_esp32.ino -- ESP32 Wi-Fi bridge (M2, T2.1/2.3/2.4).
   The STM32 owns all real-time behaviour; this only translates:
     cloud desired  -> UART $ALM/$CAN/$TST/$CAN,T  (per-slot diff + resync)
     UART $STA/$EVT/$WAV/$ACK -> cloud reported
   Framing reuses protocol/link_protocol.c (symlinked into this sketch).
   See docs/protocol.md "Bridge mapping". NETPIE shadow over REST. */
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>
#include <climits>
#include "secrets.h"
extern "C" {
#include "link_protocol.h"
}

// STM32 is on USART1 @115200. ESP32-S3: TX=GPIO5 -> STM RX(PA10), RX=GPIO4 <- STM TX(PA9).
static const int UART_TX = 5, UART_RX = 4;
static const char *SHADOW_URL = "https://api.netpie.io/v2/device/shadow/data";
static const uint32_t POLL_MS = 2000;

static String AUTH;
static link_parser_t parser;

// per-slot last config we pushed to the STM32, to diff against desired.
// NETPIE reads aren't monotonic after our own write (a GET can briefly return
// the pre-write value, see simulate-esp32.js). We deliberately do NOT do the
// confirm-by-re-reading dance here: if a stale GET makes us re-send $ALM/$CAN,
// the STM32 treats both as idempotent (overwrite / disarm), so the worst case
// is one redundant frame + reported echo, never a wrong alarm.
static String  lastSent[4];
static bool    lastArmed[4];
static long long lastTestRing = LLONG_MIN, lastTestCancel = LLONG_MIN;
static bool    firstPoll = true;

// stmCommand() <-> stmPump() handshake for the ACK/NAK we're waiting on
static String  ackPending;
static int     ackResult;   // 0 none, 1 ACK, 2 NAK

/* ----------------------------- cloud REST ----------------------------- */

static bool shadowGet(JsonDocument &doc) {
  WiFiClientSecure c; c.setInsecure();        // shortcut: skip TLS cert check, demo only
  HTTPClient h;
  if (!h.begin(c, SHADOW_URL)) return false;
  h.addHeader("Authorization", AUTH);
  int rc = h.GET();
  bool ok = rc == 200;
  if (ok) ok = !deserializeJson(doc, h.getString());
  h.end();
  return ok;
}

static bool shadowPut(const String &body) {
  WiFiClientSecure c; c.setInsecure();
  HTTPClient h;
  if (!h.begin(c, SHADOW_URL)) return false;
  h.addHeader("Authorization", AUTH);
  h.addHeader("Content-Type", "application/json");
  int rc = h.PUT(body);
  h.end();
  return rc > 0 && rc < 300;
}

// PUT {"data":{<branch>:<partial>}} where partial is a JSON object literal string
static bool putBranch(const char *branch, const String &partialObj) {
  String body = String("{\"data\":{\"") + branch + "\":" + partialObj + "}}";
  return shadowPut(body);
}

/* --------------------------- UART to STM32 ---------------------------- */

static void stmSend(const char *cmd, const char *args) {
  link_msg_t m;
  strncpy(m.cmd, cmd, sizeof m.cmd - 1); m.cmd[sizeof m.cmd - 1] = 0;
  strncpy(m.args, args, sizeof m.args - 1); m.args[sizeof m.args - 1] = 0;
  char frame[LINK_MAX_FRAME];
  int n = link_build(&m, frame, sizeof frame);
  if (n > 0) Serial1.write((const uint8_t *)frame, n);
}

static void dispatchFromStm(const link_msg_t *m);  // fwd

static void stmPump() {
  while (Serial1.available()) {
    link_msg_t m;
    if (!link_feed(&parser, (char)Serial1.read(), &m)) continue;
    if (!strcmp(m.cmd, "ACK") || !strcmp(m.cmd, "NAK")) {
      // args = "CMD" or "CMD,ERR" — first field is the command being answered
      char acked[4] = {0};
      for (int i = 0; i < 3 && m.args[i] && m.args[i] != ','; i++) acked[i] = m.args[i];
      if (ackPending.length() && ackPending == acked)
        ackResult = m.cmd[0] == 'A' ? 1 : 2;
      else dispatchFromStm(&m);   // stray ack, ignore via dispatch (no-op)
    } else {
      dispatchFromStm(&m);
    }
  }
}

// send a command and wait for its ACK/NAK; up to 3 tries, 200 ms each
static bool stmCommand(const char *cmd, const char *args) {
  for (int tryN = 0; tryN < 3; tryN++) {
    ackPending = cmd; ackResult = 0;
    stmSend(cmd, args);
    uint32_t t0 = millis();
    while (millis() - t0 < 200) {
      stmPump();
      if (ackResult) { ackPending = ""; return ackResult == 1; }
      delay(1);
    }
  }
  ackPending = "";
  return false;
}

/* --------------------- STM32 events -> cloud reported ----------------- */

static String nowHms() {
  time_t t = time(nullptr); struct tm tmv; localtime_r(&t, &tmv);
  char b[9]; strftime(b, sizeof b, "%H:%M:%S", &tmv); return String(b);
}
static String hhmmssToClock(const char *s) {   // "070000" -> "07:00:00"
  char b[9]; snprintf(b, sizeof b, "%c%c:%c%c:%c%c", s[0], s[1], s[2], s[3], s[4], s[5]);
  return String(b);
}
// split CSV in place into up to n fields
static int split(char *s, char *f[], int n) {
  int c = 0; if (!*s) return 0; f[c++] = s;
  for (; *s && c < n; s++) if (*s == ',') { *s = 0; f[c++] = s + 1; }
  for (; *s; s++) if (*s == ',') *s = 0;
  return c;
}

static void dispatchFromStm(const link_msg_t *m) {
  char a[LINK_MAX_ARGS]; strncpy(a, m->args, sizeof a - 1); a[sizeof a - 1] = 0;
  char *f[6]; int nf = split(a, f, 6);

  if (!strcmp(m->cmd, "STA") && nf >= 5) {         // state,hhmmss,rs,cnt,N
    int rs = f[2][0] == '-' ? -1 : f[2][0] == 'T' ? -2 : atoi(f[2]);
    String r = String("{\"state\":\"") + f[0] + "\",\"rtc_time\":\"" + hhmmssToClock(f[1]) +
               "\",\"ring_slot\":" + rs + ",\"wave_count\":" + atoi(f[3]) +
               ",\"last_seen\":" + (long)time(nullptr) + "}";
    putBranch("reported", r);
  } else if (!strcmp(m->cmd, "WAV") && nf >= 2) {  // slot,cnt,N
    putBranch("reported", String("{\"wave_count\":") + atoi(f[1]) + "}");
  } else if (!strcmp(m->cmd, "EVT") && nf >= 2) {
    int slot = atoi(f[1]);
    if (!strcmp(f[0], "RINGING")) {
      putBranch("reported", String("{\"state\":\"RINGING\",\"ring_slot\":") + slot + "}");
    } else if (!strcmp(f[0], "DISMISSED") && nf >= 3) {
      putBranch("reported", String("{\"state\":\"DISMISSED\",\"ring_slot\":-1,\"last_dismiss\":{\"slot\":") +
                slot + ",\"sec\":" + atoi(f[2]) + "}}");
    } else if (!strcmp(f[0], "SKIPPED")) {
      putBranch("reported", String("{\"last_skipped\":{\"slot\":") + slot + ",\"at\":\"" + nowHms() + "\"}}");
    } else if (!strcmp(f[0], "DISARMED")) {
      // the only write to desired: a one-shot that fired must not re-arm on resync
      String off = String("{\"alarms\":{\"") + slot + "\":{\"armed\":false}}}";
      putBranch("reported", off);
      putBranch("desired", off);
      lastArmed[slot] = false;
    }
  }
  // stray ACK/NAK reaching here: nothing to do
}

/* ----------------- cloud desired -> UART commands --------------------- */

static long clockToSec(const char *t) {           // "HH:MM:SS"
  int hh = (t[0] - '0') * 10 + (t[1] - '0');
  int mm = (t[3] - '0') * 10 + (t[4] - '0');
  int ss = (t[6] - '0') * 10 + (t[7] - '0');
  return hh * 3600L + mm * 60 + ss;
}
static long nowSec() {
  time_t t = time(nullptr); struct tm v; localtime_r(&t, &v);
  return v.tm_hour * 3600L + v.tm_min * 60 + v.tm_sec;
}

// send $ALM for a slot; on ACK echo the config into reported
static void armSlot(int slot, JsonObject a) {
  const char *time8 = a["time"] | "00:00:00";
  int waves = a["wave_target"] | 1;
  int days  = a["days"] | 0;
  char hhmmss[7] = { time8[0], time8[1], time8[3], time8[4], time8[6], time8[7], 0 };
  char args[LINK_MAX_ARGS]; snprintf(args, sizeof args, "%d,%s,%d,%02X", slot, hhmmss, waves, days & 0xFF);
  if (stmCommand("ALM", args)) {
    String r = String("{\"alarms\":{\"") + slot + "\":{\"time\":\"" + time8 +
               "\",\"days\":" + days + ",\"wave_target\":" + waves + ",\"armed\":true}}}";
    putBranch("reported", r);
    lastArmed[slot] = true;
  }
}

static void pollDesired() {
  JsonDocument doc;
  if (!shadowGet(doc)) { Serial.println("[cloud] GET failed"); return; }
  JsonObject desired = doc["data"]["desired"];
  JsonObject alarms = desired["alarms"];

  if (firstPoll) {                                 // boot / reconnect resync
    firstPoll = false;
    lastTestRing = desired["test_ring"] | LLONG_MIN;
    lastTestCancel = desired["test_cancel"] | LLONG_MIN;
    stmCommand("CLR", "");
    for (int s = 0; s < 4; s++) { lastSent[s] = ""; lastArmed[s] = false; }
    for (JsonPair kv : alarms) {
      int s = atoi(kv.key().c_str()); if (s < 0 || s > 3) continue;
      JsonObject a = kv.value();
      if (!(a["exists"] | false) || !(a["armed"] | false)) continue;
      const char *time8 = a["time"] | "00:00:00";
      int days = a["days"] | 0;
      if (days == 0 && clockToSec(time8) <= nowSec()) {     // one-shot already passed
        String off = String("{\"alarms\":{\"") + s + "\":{\"armed\":false}}}";
        putBranch("desired", off); putBranch("reported", off);
      } else {
        armSlot(s, a);
      }
    }
    return;                                        // don't also diff on the resync poll
  }

  for (int s = 0; s < 4; s++) {
    char key[2] = { char('0' + s), 0 };
    JsonObject a = alarms[key];
    bool exists = a && (a["exists"] | false);
    bool armed  = exists && (a["armed"] | false);
    String sig = exists ? (String(a["time"] | "") + "|" + String((int)(a["days"] | 0)) + "|" +
                           String((int)(a["wave_target"] | 0)) + "|" + String(armed)) : "";
    if (sig == lastSent[s]) continue;
    lastSent[s] = sig;
    if (armed) {
      armSlot(s, a);
    } else if (lastArmed[s] || exists) {           // disarmed or deleted
      char args[4]; snprintf(args, sizeof args, "%d", s);
      if (stmCommand("CAN", args)) {
        putBranch("reported", String("{\"alarms\":{\"") + s + "\":{\"armed\":false}}}");
        lastArmed[s] = false;
      }
    }
  }

  long long tr = desired["test_ring"] | LLONG_MIN;
  if (tr != lastTestRing) { lastTestRing = tr; char n[4]; snprintf(n, 4, "%d", (int)(desired["test_waves"] | 5)); stmCommand("TST", n); }
  long long tc = desired["test_cancel"] | LLONG_MIN;
  if (tc != lastTestCancel) { lastTestCancel = tc; stmCommand("CAN", "T"); }
}

/* ------------------------------- setup -------------------------------- */

void setup() {
  Serial.begin(115200);
  delay(1500);                     // let the USB-CDC host attach before logging
  Serial.println("\n[boot] smart_alarm_esp32");
  Serial1.begin(115200, SERIAL_8N1, UART_RX, UART_TX);
  link_parser_reset(&parser);
  AUTH = String("Device ") + NETPIE_CLIENT_ID + ":" + NETPIE_TOKEN;

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("WiFi");
  while (WiFi.status() != WL_CONNECTED) { delay(300); Serial.print("."); }
  Serial.print(" connected, IP="); Serial.println(WiFi.localIP());

  configTzTime("ICT-7", "pool.ntp.org", "time.google.com");   // device local = UTC+7
  while (time(nullptr) < 100000) delay(200);                  // wait for NTP
  Serial.println("[boot] NTP synced, sending TIM to STM32");

  // push NTP time to the STM32 RTC: $TIM,YYMMDDhhmmss,w  (w = weekday 1..7, Mon=1)
  time_t t = time(nullptr); struct tm v; localtime_r(&t, &v);
  int w = v.tm_wday == 0 ? 7 : v.tm_wday;        // tm: Sun=0 -> 7
  char args[20];
  snprintf(args, sizeof args, "%02d%02d%02d%02d%02d%02d,%d",
           v.tm_year % 100, v.tm_mon + 1, v.tm_mday, v.tm_hour, v.tm_min, v.tm_sec, w);
  stmCommand("TIM", args);
}

void loop() {
  static uint32_t lastPoll = 0, lastHb = 0;
  stmPump();                                       // process async STA/EVT/WAV
  if (millis() - lastPoll >= POLL_MS) { lastPoll = millis(); pollDesired(); }
  if (millis() - lastHb >= 5000) {                 // heartbeat log + cloud liveness
    lastHb = millis();
    bool up = WiFi.status() == WL_CONNECTED;
    Serial.printf("[hb] wifi=%s ip=%s heap=%u\n", up ? "up" : "down",
                  WiFi.localIP().toString().c_str(), (unsigned)ESP.getFreeHeap());
    // Liveness only: last_seen so the dashboard shows the device online even
    // before/without the STM32. rtc_time is owned solely by $STA (DS1302) --
    // writing an NTP clock here too made the two sources fight and the
    // dashboard clock jump backwards.
    if (up && time(nullptr) > 100000)
      putBranch("reported", String("{\"last_seen\":") + (long)time(nullptr) + "}");
  }
  if (WiFi.status() != WL_CONNECTED) { WiFi.reconnect(); firstPoll = true; delay(500); }
}
