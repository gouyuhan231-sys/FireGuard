// =====================================================================
//  FireGuard Node — configuration
//  Board: LoLin NodeMCU V3 (ESP8266, ESP-12E)
//  Arduino IDE board: "NodeMCU 1.0 (ESP-12E Module)"
// =====================================================================
#pragma once

// ---------------- Identity ----------------
#define DEVICE_ID   "fireguard-node-01"   // must exist in Supabase table device_config

// ---------------- Cloud (Supabase) ----------------
// The publishable key is designed to be public (same as in the web dashboard).
// What it may do is limited by Row Level Security in the database:
// insert sensor readings, read data, change alarm settings. Nothing else.
#define SUPABASE_URL  "https://rkfopixqpjhokrrgzyfr.supabase.co"
#define SUPABASE_KEY  "sb_publishable_U3Pa26H6gcx1FOAvO2rDYw_MwPUguAQ"

// ---------------- Hardware options (match what you wired) ----------------
// Escape-route sensor: 1 = HC-SR04 ultrasonic (needs a resistor divider on ECHO)
//                      0 = IR obstacle module (3.3 V, no resistors needed)
#define EXIT_SENSOR_ULTRASONIC  1

// 1 = green + yellow LEDs connected (each through two ~2.5 kOhm resistors in parallel), 0 = no LEDs
#define USE_EXTERNAL_LEDS       1

// Buzzer module "MH-FMD, low level trigger":
// 1 = passive buzzer (needs a tone)  0 = active buzzer (sounds on its own)
// Run firmware/tests/01_leds_buzzer_test to find out which one you have.
#define BUZZER_PASSIVE          1

// ---------------- Pins (NodeMCU labels) ----------------
#define PIN_LED_GREEN    D0    // GPIO16
#define PIN_DHT          D1    // GPIO5   DHT22 data
#define PIN_SERVO        D2    // GPIO4   SG90 signal (orange wire)
#define PIN_BUTTON       D3    // GPIO0   onboard FLASH button = silence alarm
#define PIN_BUZZER       D4    // GPIO2   buzzer I/O (LOW = on). Must be HIGH at boot -> OK
#define PIN_US_TRIG      D5    // GPIO14  HC-SR04 TRIG
#define PIN_EXIT_IN      D6    // GPIO12  HC-SR04 ECHO (via divider) or IR module OUT
#define PIN_PIR          D7    // GPIO13  PIR OUT
#define PIN_LED_YELLOW   3     // RX pin (GPIO3). Serial runs TX-only so RX is free.
                               // (D8/GPIO15 was used first; moved after a faulty D8 contact)
#define PIN_FLAME        A0    // flame sensor AO (sensor powered from 3V3)

// ---------------- Default thresholds (overwritten by the cloud config) ----------------
#define DEF_TEMP_WARN_C        40.0f   // heat WARNING (fixed temperature)
#define DEF_TEMP_DANGER_C      55.0f   // heat DANGER
#define DEF_RISE_WARN_C_MIN     5.0f   // heat WARNING (rate-of-rise, degC per minute)
#define DEF_FLAME_THRESHOLD      300   // flame_level (0-1023) above this = flame
#define DEF_EXIT_BLOCK_S          10   // obstructed this long = escape route blocked
#define EXIT_CLEAR_DIST_CM      40.0f  // ultrasonic: object closer than this = obstructed

// Flame sensor AO is HIGH with no flame and drops when it sees IR.
// flame_level = 1023 - analogRead(A0), so a bigger number = stronger flame.
#define FLAME_INVERT           true

// ---------------- Vent (servo) ----------------
#define VENT_CLOSED_DEG          0
#define VENT_OPEN_DEG           90

// ---------------- Timing ----------------
#define SENSOR_PERIOD_MS       500UL    // fast sensors (flame, exit, PIR)
#define DHT_PERIOD_MS         2000UL    // DHT22 can be read at most every 2 s
#define PUBLISH_PERIOD_MS     5000UL    // telemetry to the cloud
#define CONFIG_PERIOD_MS     10000UL    // poll remote config / commands
#define LEVEL_HOLD_MS         5000UL    // calm this long before the level drops
#define LOCAL_MUTE_MS        60000UL    // FLASH button silences the alarm for 60 s
#define PIR_WARMUP_MS        60000UL    // PIR needs ~1 min to settle after power-on
#define PEOPLE_RECENT_S        300      // motion within 5 min = "people may be nearby"
#define HTTP_TIMEOUT_MS       5000
