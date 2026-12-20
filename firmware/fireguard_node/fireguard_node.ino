/*
 * =====================================================================
 *  FireGuard Node — IoT fire early-warning & escape-route monitor
 *  CPC357 IoT Architecture & Smart Applications (UN SDG 11)
 *
 *  Board : LoLin NodeMCU V3 (ESP8266)   IDE board: "NodeMCU 1.0 (ESP-12E Module)"
 *  Libs  : DHT sensor library (Adafruit) + Adafruit Unified Sensor, ArduinoJson 7
 *          (ESP8266WiFi, ESP8266HTTPClient, Servo come with the esp8266 board package)
 *
 *  Sensors  : DHT22 (temperature/humidity), IR flame sensor (analog),
 *             HC-SR04 ultrasonic or IR obstacle (escape route), PIR (occupancy)
 *  Actuators: buzzer, green/yellow LEDs, SG90 servo (smoke vent)
 *
 *  Risk levels (same rules run again in the cloud):
 *    0 NORMAL  - all normal                         green LED, vent closed
 *    1 WARNING - high temp OR temp rising fast       yellow LED, chirp every 3 s
 *                OR escape route blocked
 *    2 DANGER  - flame OR very high temp             yellow blinking, beeping, vent OPEN
 *    3 FIRE    - flame AND heat (2 sensors agree)    yellow fast blink, siren, vent OPEN
 *
 *  The node works offline (local alarm). When WiFi is up it sends a reading
 *  to Supabase every 5 s (plus immediately on a level change) and polls the
 *  cloud every 10 s for thresholds, remote mute and vent override.
 * =====================================================================
 */

#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecureBearSSL.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <Servo.h>
#include "config.h"

#if __has_include("secrets.h")
  #include "secrets.h"
#else
  #error "secrets.h not found: copy secrets_example.h, rename it to secrets.h and enter your WiFi details."
#endif

// ---------------------------------------------------------------------
//  Types & state
// ---------------------------------------------------------------------
enum RiskLevel : uint8_t { RISK_NORMAL = 0, RISK_WARNING = 1, RISK_DANGER = 2, RISK_FIRE = 3 };
const char* const RISK_LABEL[] = { "NORMAL", "WARNING", "DANGER", "FIRE" };

struct Settings {                       // defaults, then replaced by the cloud
  float tempWarn    = DEF_TEMP_WARN_C;
  float tempDanger  = DEF_TEMP_DANGER_C;
  float riseWarn    = DEF_RISE_WARN_C_MIN;
  int   flameThresh = DEF_FLAME_THRESHOLD;
  int   exitBlockS  = DEF_EXIT_BLOCK_S;
  char  ventMode[8] = "auto";           // auto | open | closed
} cfg;

struct Readings {
  float tempC       = NAN;
  float humidity    = NAN;
  float tempRise    = NAN;              // degC per minute
  int   flameLevel  = 0;                // 0..1023, higher = stronger IR
  bool  flame       = false;
  float exitDistCm  = -1;               // -1 = no echo / IR sensor
  bool  exitBlocked = false;
  bool  motion      = false;
} rd;

DHT   dht(PIN_DHT, DHT22);
Servo vent;
BearSSL::WiFiClientSecure tls;
HTTPClient http;

RiskLevel currentLevel = RISK_NORMAL;
unsigned long levelCalmSince   = 0;
unsigned long exitObstructedAt = 0;
unsigned long lastMotionMs     = 0;
bool          everMotion       = false;
unsigned long localMuteUntil   = 0;     // FLASH button
unsigned long cloudMuteUntil   = 0;     // dashboard "silence" button
bool          ventOpen         = false;
unsigned long ventDetachAt     = 0;
bool          cloudOk          = false;
int           httpFailures     = 0;

unsigned long lastSensorMs = 0, lastDhtMs = 0, lastPublishMs = 0, lastConfigMs = 0;
unsigned long bootMs = 0, lastDhtOkMs = 0;

// rate-of-rise: one temperature sample every 2 s, 60 s window
const int   RISE_N = 31;
float       riseBuf[RISE_N];
unsigned long riseT[RISE_N];
int         riseIdx = 0, riseCount = 0;

// forward declarations
void publishReading(const char* why);
void changeLevel(RiskLevel lvl);

// ---------------------------------------------------------------------
//  Small helpers
// ---------------------------------------------------------------------
void buzzerOff() {
#if BUZZER_PASSIVE
  noTone(PIN_BUZZER);
#endif
  digitalWrite(PIN_BUZZER, HIGH);       // low-level trigger: HIGH = silent
}

void buzzerOn(int freq) {
#if BUZZER_PASSIVE
  tone(PIN_BUZZER, freq);
#else
  (void)freq;
  digitalWrite(PIN_BUZZER, LOW);
#endif
}

void setLeds(bool green, bool yellow) {
#if USE_EXTERNAL_LEDS
  digitalWrite(PIN_LED_GREEN, green ? HIGH : LOW);
  digitalWrite(PIN_LED_YELLOW, yellow ? HIGH : LOW);
#else
  (void)green; (void)yellow;
#endif
}

void moveVent(bool open) {
  if (open == ventOpen && ventDetachAt == 0) return;
  ventOpen = open;
  vent.attach(PIN_SERVO, 500, 2400);
  vent.write(open ? VENT_OPEN_DEG : VENT_CLOSED_DEG);
  ventDetachAt = millis() + 700;        // detach after the move: no jitter, less current
  Serial.printf("[VENT] %s\n", open ? "OPEN" : "CLOSED");
}

bool alarmMuted() {
  unsigned long now = millis();
  return (localMuteUntil && (long)(localMuteUntil - now) > 0) ||
         (cloudMuteUntil && (long)(cloudMuteUntil - now) > 0);
}

int secondsSinceMotion() {
  if (!everMotion) return -1;
  return (int)((millis() - lastMotionMs) / 1000UL);
}

// ---------------------------------------------------------------------
//  Sensors
// ---------------------------------------------------------------------
float readUltrasonicCm() {
  digitalWrite(PIN_US_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_US_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_US_TRIG, LOW);
  unsigned long us = pulseIn(PIN_EXIT_IN, HIGH, 25000UL);   // ~4 m max
  if (us == 0) return -1;
  return us * 0.0343f / 2.0f;
}

void readFastSensors() {
  unsigned long now = millis();

  // flame (analog, averaged)
  long sum = 0;
  for (int i = 0; i < 4; i++) sum += analogRead(PIN_FLAME);
  int raw = sum / 4;
  rd.flameLevel = FLAME_INVERT ? 1023 - raw : raw;
  rd.flameLevel = constrain(rd.flameLevel, 0, 1023);
  rd.flame = rd.flameLevel >= cfg.flameThresh;

  // escape route
  bool obstructed;
#if EXIT_SENSOR_ULTRASONIC
  // The HC-SR04 occasionally misses an echo (angled or soft surfaces).
  // Bridge up to 3 consecutive misses with the last good distance so that a
  // single miss does not reset the "blocked" timer.
  static float   lastGoodCm = -1;
  static uint8_t misses = 0;
  float cm = readUltrasonicCm();
  if (cm < 0) {
    if (++misses <= 3) cm = lastGoodCm;
  } else {
    misses = 0;
    lastGoodCm = cm;
  }
  rd.exitDistCm = cm;
  obstructed = rd.exitDistCm > 0 && rd.exitDistCm < EXIT_CLEAR_DIST_CM;
#else
  rd.exitDistCm = -1;
  obstructed = digitalRead(PIN_EXIT_IN) == LOW;               // IR module: LOW = obstacle
#endif
  if (obstructed) {
    if (exitObstructedAt == 0) exitObstructedAt = now;
    rd.exitBlocked = (now - exitObstructedAt) >= (unsigned long)cfg.exitBlockS * 1000UL;
  } else {
    exitObstructedAt = 0;
    rd.exitBlocked = false;
  }

  // PIR (ignored while warming up)
  rd.motion = (now - bootMs > PIR_WARMUP_MS) && digitalRead(PIN_PIR) == HIGH;
  if (rd.motion) { lastMotionMs = now; everMotion = true; }
}

void readDht() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  unsigned long now = millis();
  if (!isnan(t) && !isnan(h)) {
    rd.tempC = t;
    rd.humidity = h;
    lastDhtOkMs = now;

    // store for rate-of-rise
    riseBuf[riseIdx] = t;
    riseT[riseIdx] = now;
    riseIdx = (riseIdx + 1) % RISE_N;
    if (riseCount < RISE_N) riseCount++;

    // oldest sample in the buffer vs. now
    int oldest = (riseCount < RISE_N) ? 0 : riseIdx;
    float dtMin = (now - riseT[oldest]) / 60000.0f;
    rd.tempRise = (dtMin >= 0.75f) ? (t - riseBuf[oldest]) / dtMin : NAN;
  } else if (now - lastDhtOkMs > 10000UL) {
    rd.tempC = rd.humidity = rd.tempRise = NAN;               // sensor lost
  }
}

// ---------------------------------------------------------------------
//  Risk fusion (identical rules to the cloud trigger)
// ---------------------------------------------------------------------
RiskLevel evaluateRisk() {
  bool heatDanger = !isnan(rd.tempC) && rd.tempC >= cfg.tempDanger;
  bool heatWarn   = heatDanger
                    || (!isnan(rd.tempC) && rd.tempC >= cfg.tempWarn)
                    || (!isnan(rd.tempRise) && rd.tempRise >= cfg.riseWarn);
  if (rd.flame && heatWarn)       return RISK_FIRE;
  if (rd.flame || heatDanger)     return RISK_DANGER;
  if (heatWarn || rd.exitBlocked) return RISK_WARNING;
  return RISK_NORMAL;
}

void updateLevel(RiskLevel target) {
  unsigned long now = millis();
  if (target > currentLevel) {
    levelCalmSince = 0;
    changeLevel(target);
  } else if (target < currentLevel) {
    if (levelCalmSince == 0) levelCalmSince = now;
    if (now - levelCalmSince >= LEVEL_HOLD_MS) { levelCalmSince = 0; changeLevel(target); }
  } else {
    levelCalmSince = 0;
  }
}

void changeLevel(RiskLevel lvl) {
  Serial.printf("[EVENT] %s -> %s\n", RISK_LABEL[currentLevel], RISK_LABEL[lvl]);
  if (lvl > currentLevel) localMuteUntil = 0;                 // escalation cancels local mute
  currentLevel = lvl;
  publishReading("event");                                    // tell the cloud right away
}

// ---------------------------------------------------------------------
//  Outputs (non-blocking patterns)
// ---------------------------------------------------------------------
void driveOutputs() {
  unsigned long now = millis();

  // LEDs
  switch (currentLevel) {
    case RISK_NORMAL:  setLeds(true,  false); break;
    case RISK_WARNING: setLeds(false, true);  break;
    case RISK_DANGER:  setLeds(false, (now / 500) % 2); break;
    case RISK_FIRE:    setLeds(false, (now / 150) % 2); break;
  }

  // buzzer
  static int lastFreq = -1;
  int freq = 0;
  if (!alarmMuted()) {
    switch (currentLevel) {
      case RISK_WARNING: freq = (now % 3000 < 120) ? 2000 : 0; break;
      case RISK_DANGER:  freq = (now % 600  < 300) ? 2500 : 0; break;
      case RISK_FIRE:    freq = ((now / 250) % 2) ? 2900 : 1900; break;
      default: freq = 0;
    }
  }
  if (freq != lastFreq) {
    if (freq > 0) buzzerOn(freq); else buzzerOff();
    lastFreq = freq;
  }

  // vent: cloud override, otherwise open from DANGER upward
  bool wantOpen;
  if (strcmp(cfg.ventMode, "open") == 0)        wantOpen = true;
  else if (strcmp(cfg.ventMode, "closed") == 0) wantOpen = false;
  else                                          wantOpen = currentLevel >= RISK_DANGER;
  if (wantOpen != ventOpen) moveVent(wantOpen);
  if (ventDetachAt && (long)(now - ventDetachAt) >= 0) { vent.detach(); ventDetachAt = 0; }
}

void checkButton() {
  static bool last = false;
  bool pressed = digitalRead(PIN_BUTTON) == LOW;
  if (pressed && !last && currentLevel != RISK_NORMAL) {
    localMuteUntil = millis() + LOCAL_MUTE_MS;
    if (localMuteUntil == 0) localMuteUntil = 1;
    Serial.println("[INFO] Alarm silenced for 60 s (FLASH button)");
  }
  last = pressed;
}

// ---------------------------------------------------------------------
//  Cloud (Supabase REST API over HTTPS)
// ---------------------------------------------------------------------
bool httpBegin(const String& path) {
  http.setReuse(true);                     // keep the TLS connection open between requests
  http.setTimeout(HTTP_TIMEOUT_MS);
  if (!http.begin(tls, String(SUPABASE_URL) + path)) return false;
  http.addHeader("apikey", SUPABASE_KEY);  // publishable key goes in the apikey header only
  return true;
}

void noteHttpResult(int code, const char* what) {
  bool ok = code >= 200 && code < 300;
  if (ok) {
    if (!cloudOk) Serial.println("[CLOUD] connected");
    cloudOk = true;
    httpFailures = 0;
  } else {
    httpFailures++;
    cloudOk = false;
    Serial.printf("[CLOUD] %s failed: %d %s\n", what, code,
                  code < 0 ? http.errorToString(code).c_str() : "");
    if (code > 0) Serial.println(http.getString());
  }
}

void publishReading(const char* why) {
  JsonDocument doc;
  doc["device_id"] = DEVICE_ID;
  doc["uptime_s"]  = (millis() - bootMs) / 1000UL;
  if (isnan(rd.tempC))    doc["temp_c"]    = nullptr; else doc["temp_c"]    = round(rd.tempC * 10) / 10.0;
  if (isnan(rd.humidity)) doc["humidity"]  = nullptr; else doc["humidity"]  = round(rd.humidity * 10) / 10.0;
  if (isnan(rd.tempRise)) doc["temp_rise"] = nullptr; else doc["temp_rise"] = round(rd.tempRise * 100) / 100.0;
  doc["flame_level"]   = rd.flameLevel;
  doc["flame"]         = rd.flame;
  if (rd.exitDistCm < 0)  doc["exit_dist_cm"] = nullptr; else doc["exit_dist_cm"] = round(rd.exitDistCm * 10) / 10.0;
  doc["exit_blocked"]  = rd.exitBlocked;
  doc["motion"]        = rd.motion;
  doc["last_motion_s"] = secondsSinceMotion();
  doc["risk_level"]    = (int)currentLevel;
  doc["vent_open"]     = ventOpen;
  doc["alarm_muted"]   = alarmMuted();
  doc["rssi"]          = WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;

  String body;
  serializeJson(doc, body);
  Serial.printf("[%s] T=%s C  H=%s %%  rise=%s C/min  flame=%d%s  exit=%s%s  motion=%d  level=%s\n",
                why,
                isnan(rd.tempC) ? "--" : String(rd.tempC, 1).c_str(),
                isnan(rd.humidity) ? "--" : String(rd.humidity, 0).c_str(),
                isnan(rd.tempRise) ? "--" : String(rd.tempRise, 1).c_str(),
                rd.flameLevel, rd.flame ? "(FLAME)" : "",
                rd.exitDistCm < 0 ? "--" : (String(rd.exitDistCm, 0) + "cm").c_str(),
                rd.exitBlocked ? "(BLOCKED)" : "",
                rd.motion, RISK_LABEL[currentLevel]);

  if (WiFi.status() != WL_CONNECTED) return;
  if (!httpBegin("/rest/v1/readings")) { noteHttpResult(-1, "POST"); return; }
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Prefer", "return=minimal");
  int code = http.POST(body);
  noteHttpResult(code, "POST reading");
  http.end();
}

void pollConfig() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (!httpBegin(String("/rest/v1/v_device_config?device_id=eq.") + DEVICE_ID)) return;
  int code = http.GET();
  if (code == 200) {
    String payload = http.getString();
    JsonDocument doc;
    if (!deserializeJson(doc, payload) && doc.is<JsonArray>() && doc.size() > 0) {
      JsonObject c = doc[0];
      cfg.tempWarn    = c["temp_warn_c"]         | cfg.tempWarn;
      cfg.tempDanger  = c["temp_danger_c"]       | cfg.tempDanger;
      cfg.riseWarn    = c["rise_warn_c_per_min"] | cfg.riseWarn;
      cfg.flameThresh = c["flame_threshold"]     | cfg.flameThresh;
      cfg.exitBlockS  = c["exit_block_s"]        | cfg.exitBlockS;
      strlcpy(cfg.ventMode, c["vent_mode"] | "auto", sizeof(cfg.ventMode));

      long long muteUntil = c["mute_until_epoch"] | 0LL;
      long long serverNow = c["server_epoch"]     | 0LL;
      long long remaining = muteUntil - serverNow;               // seconds, server clock
      if (remaining > 0 && remaining < 3600) {
        cloudMuteUntil = millis() + (unsigned long)remaining * 1000UL;
        if (cloudMuteUntil == 0) cloudMuteUntil = 1;
      } else {
        cloudMuteUntil = 0;
      }
    }
  }
  noteHttpResult(code, "GET config");
  http.end();
}

void maintainWifi() {
  static unsigned long lastTry = 0;
  static bool wasConnected = false;
  bool connected = WiFi.status() == WL_CONNECTED;
  if (connected && !wasConnected) {
    Serial.printf("[WIFI] connected, IP %s, RSSI %d dBm\n",
                  WiFi.localIP().toString().c_str(), WiFi.RSSI());
    lastConfigMs = 0;                                         // fetch config right away
  }
  if (!connected && wasConnected) { Serial.println("[WIFI] lost connection"); cloudOk = false; }
  wasConnected = connected;
  if (!connected && millis() - lastTry > 15000UL) {
    lastTry = millis();
    Serial.printf("[WIFI] connecting to %s ...\n", WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
}

// ---------------------------------------------------------------------
//  Setup & loop
// ---------------------------------------------------------------------
void setup() {
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, HIGH);          // silence the low-trigger buzzer first
  // TX-only serial: the Serial Monitor still works, and RX (GPIO3) is free for the yellow LED
  Serial.begin(115200, SERIAL_8N1, SERIAL_TX_ONLY);
  delay(200);
  Serial.println("\n\n=== FireGuard Node (ESP8266) ===");
  bootMs = millis();

#if USE_EXTERNAL_LEDS
  pinMode(PIN_LED_GREEN, OUTPUT);
  pinMode(PIN_LED_YELLOW, OUTPUT);
#endif
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  pinMode(PIN_PIR, INPUT);
#if EXIT_SENSOR_ULTRASONIC
  pinMode(PIN_US_TRIG, OUTPUT);
  digitalWrite(PIN_US_TRIG, LOW);
  pinMode(PIN_EXIT_IN, INPUT);
#else
  pinMode(PIN_EXIT_IN, INPUT_PULLUP);
#endif

  setLeds(true, true);                     // lamp test
  dht.begin();
  ventOpen = true;                         // force the first move to "closed"
  moveVent(false);
  delay(500);
  setLeds(false, false);

  tls.setInsecure();                       // see README "Security notes"
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("[WIFI] connecting to %s ...\n", WIFI_SSID);
  Serial.println("[INFO] PIR warming up for 60 s; flame and heat detection already active.");
}

void loop() {
  unsigned long now = millis();
  maintainWifi();
  checkButton();

  if (now - lastDhtMs >= DHT_PERIOD_MS || lastDhtMs == 0) { lastDhtMs = now; readDht(); }
  if (now - lastSensorMs >= SENSOR_PERIOD_MS) {
    lastSensorMs = now;
    readFastSensors();
    updateLevel(evaluateRisk());
  }

  driveOutputs();

  if (now - lastPublishMs >= PUBLISH_PERIOD_MS) { lastPublishMs = now; publishReading("data"); }
  if (now - lastConfigMs >= CONFIG_PERIOD_MS || lastConfigMs == 0) {
    lastConfigMs = now == 0 ? 1 : now;
    pollConfig();
  }
  delay(5);                                // let the WiFi stack breathe
}
