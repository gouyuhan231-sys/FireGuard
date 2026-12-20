/*
 * Test 07 — WiFi + Supabase cloud   (Serial Monitor 115200)
 * Needs no sensors. Fill in your WiFi name/password below first
 * (2.4 GHz only — a phone hotspot is easiest). Do not commit real passwords.
 *
 * Expect:
 *   [1] WiFi connected + IP address
 *   [2] GET config -> HTTP 200 and a JSON line with the thresholds
 *   [3] POST test reading -> HTTP 201   (the reading appears on the dashboard)
 * Troubleshooting:
 *   WiFi FAILED -> wrong name/password, or the network is 5 GHz / needs a login page
 *   HTTP -1 / connection failed -> no internet on that WiFi
 *   HTTP 401 / 403 -> key or table name typed wrong
 */
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecureBearSSL.h>

const char* WIFI_SSID     = "your-wifi-name";
const char* WIFI_PASSWORD = "your-wifi-password";

const char* SUPABASE_URL = "https://rkfopixqpjhokrrgzyfr.supabase.co";
const char* SUPABASE_KEY = "sb_publishable_U3Pa26H6gcx1FOAvO2rDYw_MwPUguAQ";

BearSSL::WiFiClientSecure tls;

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\nTest 07: WiFi + cloud");

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("[1] connecting to %s", WIFI_SSID);
  for (int i = 0; i < 40 && WiFi.status() != WL_CONNECTED; i++) { delay(500); Serial.print("."); }
  if (WiFi.status() != WL_CONNECTED) { Serial.println("\nWiFi FAILED"); return; }
  Serial.printf("\n[1] WiFi connected, IP %s, RSSI %d dBm\n",
                WiFi.localIP().toString().c_str(), WiFi.RSSI());

  tls.setInsecure();
  HTTPClient http;

  http.begin(tls, String(SUPABASE_URL) + "/rest/v1/v_device_config?device_id=eq.fireguard-node-01");
  http.addHeader("apikey", SUPABASE_KEY);
  int code = http.GET();
  Serial.printf("[2] GET config -> HTTP %d\n", code);
  Serial.println(code > 0 ? http.getString() : http.errorToString(code));
  http.end();

  http.begin(tls, String(SUPABASE_URL) + "/rest/v1/readings");
  http.addHeader("apikey", SUPABASE_KEY);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Prefer", "return=minimal");
  code = http.POST("{\"device_id\":\"fireguard-node-01\",\"uptime_s\":0,\"temp_c\":28.0,"
                   "\"humidity\":65,\"flame_level\":0,\"flame\":false,\"exit_blocked\":false,"
                   "\"motion\":false,\"last_motion_s\":-1,\"risk_level\":0}");
  Serial.printf("[3] POST test reading -> HTTP %d %s\n", code, code == 201 ? "(OK!)" : "");
  if (code > 0 && code != 201) Serial.println(http.getString());
  http.end();
}

void loop() {}
