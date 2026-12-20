# FireGuard — IoT Fire Early-Warning & Escape-Route Monitor

**CPC357 IoT Architecture & Smart Applications — Universiti Sains Malaysia**
Supporting **UN SDG 11: Sustainable Cities and Communities** (target 11.1 safe housing, 11.5 reducing disaster losses)

| | |
|---|---|
| Live dashboard | https://fireguard-dashboard.onrender.com |
| Demo video | _YOUTUBE_URL_ |
| Hardware | LoLin NodeMCU V3 (ESP8266) + DHT22, IR flame sensor, HC-SR04, PIR, SG90 servo, buzzer, LEDs |
| Cloud | Supabase (PostgreSQL, REST API, Realtime) — region ap-southeast-1 (Singapore) |

![Wiring diagram](docs/images/wiring-diagram.svg)

## 1. Project description

Fires in dense urban housing — flats, shop-houses, student hostels — turn deadly when they are **detected late** and when **escape routes are blocked** by stored items. FireGuard is a low-cost IoT node for a corridor or common area that:

1. **Detects fire early with two independent principles**: heat (fixed temperature *and* rate-of-rise from a DHT22) and open flame (IR flame sensor).
2. **Reduces false alarms with sensor fusion**: heat alone or flame alone raises a lower level; only **flame AND heat together** confirms the top level, *FIRE*.
3. **Watches the escape route**: an ultrasonic sensor raises a warning when the corridor/fire exit stays obstructed.
4. **Knows if people are nearby**: a PIR sensor records recent movement, so an alert can say *"people may still be in the corridor — prioritise rescue here"*.
5. **Responds locally**: buzzer, status LEDs and a servo-driven smoke-vent flap work even when WiFi or the cloud is down.
6. **Runs a second, independent rule engine in the cloud**: every reading is re-evaluated in PostgreSQL, which computes its own rate-of-rise from stored history, logs every level change as an event, and produces hourly analytics.
7. **Is controllable remotely**: the dashboard can silence the alarm, override the vent and change all thresholds; the device picks the change up within ~10 s.

### Risk levels

| Level | Rule (device *and* cloud; default thresholds shown) | Local response |
|---|---|---|
| 0 NORMAL | nothing abnormal | green LED, vent closed |
| 1 WARNING | temperature ≥ 40 °C, **or** rising ≥ 5 °C/min, **or** escape route blocked ≥ 10 s | yellow LED, short chirp every 3 s |
| 2 DANGER | flame **or** temperature ≥ 55 °C | yellow LED blinking, beeping, **vent opens** |
| 3 FIRE | flame **and** (high or fast-rising temperature) | yellow LED fast blink, two-tone siren, vent open |

All thresholds are stored in the cloud (`device_config`) and editable from the dashboard (for the demo we use 38 °C / 45 °C / 3 °C per min / 20 s). Levels rise immediately but fall only after the condition has been clear for a few seconds (no flicker).

## 2. System architecture

```mermaid
flowchart LR
  subgraph Edge["Perception & edge layer — NodeMCU ESP8266"]
    DHT[DHT22<br/>temp / humidity] --> MCU
    FL[IR flame sensor<br/>A0] --> MCU
    US[HC-SR04<br/>escape route] --> MCU
    PIR[PIR<br/>occupancy] --> MCU
    MCU[Risk fusion<br/>local alarm logic] --> BZ[Buzzer + LEDs]
    MCU --> SV[Servo<br/>smoke vent]
    BTN[FLASH button<br/>silence] --> MCU
  end
  subgraph Cloud["Cloud layer — Supabase (Singapore)"]
    API[REST API<br/>PostgREST + RLS] --> R[(readings)]
    R -- BEFORE INSERT trigger --> RE[Cloud rule engine<br/>rate-of-rise, risk level]
    R -- AFTER INSERT trigger --> EV[(events)]
    R --> AN[Analytics views<br/>v_hourly_stats · v_daily_events · get_history]
    CFG[(device_config<br/>thresholds · mute · vent)]
    RT[Realtime<br/>WebSocket]
  end
  subgraph App["Application layer"]
    WEB[Web dashboard<br/>static site]
  end
  MCU -- "HTTPS POST every 5 s<br/>+ instantly on level change" --> API
  MCU -- "HTTPS GET every 10 s" --> CFG
  R --> RT
  EV --> RT
  RT -- push --> WEB
  WEB -- "queries / RPC" --> AN
  WEB -- "silence · vent · thresholds" --> CFG
```

| Layer | Component | Responsibility |
|---|---|---|
| Perception | DHT22, flame, HC-SR04, PIR | Sense heat, flame, obstruction, occupancy |
| Edge | NodeMCU firmware (`firmware/fireguard_node`) | Sampling, rate-of-rise, risk fusion, local alarm & vent, offline operation, HTTPS client |
| Network | WiFi 2.4 GHz → Internet, HTTPS (TLS) + JSON | Device → cloud telemetry; cloud → device commands (polling) |
| Cloud | Supabase PostgreSQL (`supabase/migrations`) | Storage, second rule engine (triggers), event log, analytics views, access control (RLS), realtime push |
| Application | Web dashboard (`web/index.html`) | Real-time status, history charts, hourly analytics, event log, remote control |

### Data model (summary)

| Object | Type | Purpose |
|---|---|---|
| `readings` | table | One row per device report (every 5 s): sensor values + device decision. Cloud columns (`cloud_level`, `cloud_temp_rise`, `cloud_reason`) are filled by trigger |
| `events` | table | Created by trigger when the cloud risk level changes; includes "people nearby" |
| `device_config` | table | Thresholds, vent mode, mute — the remote-control channel |
| `evaluate_reading()` | trigger fn | Cloud rule engine: rate-of-rise from stored history (45 s–3 min window), risk level, reasons, smoothing |
| `log_level_change()` | trigger fn | Writes `events` |
| `v_latest`, `v_hourly_stats`, `v_daily_events`, `v_device_config` | views | Latest status + online flag, hourly analytics (MYT), daily alert counts, device-friendly config with server epoch |
| `get_history(device, minutes)` | function | Time-bucketed history (≤ ~300 points) for charts |

### Security model

- The device and dashboard use Supabase's **publishable key**, which is meant to be public. What it can do is restricted in the database with explicit **GRANTs** and **Row Level Security**:
  - insert readings **only** for registered devices and **only** sensor columns (cloud columns cannot be forged),
  - read data, acknowledge events, change the control columns of `device_config`,
  - no deletes, no event inserts, no changes to device identity/location.
- Trigger functions are `SECURITY DEFINER` with a fixed empty `search_path`, and are not callable through the API. Supabase's security advisor reports no issues.
- Limitations (prototype): the ESP8266 uses `setInsecure()` (TLS encryption without certificate pinning), and anyone with the dashboard link can use the remote controls. Production would add per-device credentials and dashboard sign-in (Supabase Auth).

## 3. Repository structure

```
FireGuard/
├── firmware/
│   ├── fireguard_node/              main Arduino sketch (ESP8266)
│   │   ├── fireguard_node.ino
│   │   ├── config.h                 pins, options, default thresholds, cloud URL/key
│   │   └── secrets_example.h        copy to secrets.h (git-ignored) for WiFi
│   └── tests/                       one bring-up sketch per component
│       01_leds_buzzer_test  02_dht22_test  03_flame_test  04_ultrasonic_test
│       05_pir_test  06_servo_test  07_wifi_cloud_test
├── supabase/migrations/             full cloud schema (tables, triggers, views, RLS)
├── .github/workflows/keepalive.yml  pings the Supabase API every 2 days (free projects pause after 7 idle days)
├── web/index.html                   dashboard (live + demo mode)
└── docs/
    ├── HARDWARE.md                  components, pin map, sensor justification, setup guide
    └── images/                      wiring diagram, screenshots
```

## 4. Dependencies

| Part | Dependency | Version |
|---|---|---|
| IDE | Arduino IDE | 2.x |
| Board package | esp8266 by ESP8266 Community | 3.1.x (tested 3.1.2) |
| Arduino library | DHT sensor library (Adafruit) | 1.4.x |
| Arduino library | Adafruit Unified Sensor | 1.1.x |
| Arduino library | ArduinoJson (Benoit Blanchon) | 7.x |
| Built into the board package | ESP8266WiFi, ESP8266HTTPClient, BearSSL, Servo | — |
| Cloud | Supabase project (free plan), PostgreSQL 17 | — |
| Dashboard | @supabase/supabase-js (CDN) | 2.119.2 |
| Dashboard | Chart.js (CDN) | 4.4.1 |

## 5. Setup & installation

### 5.1 Hardware
Follow **[docs/HARDWARE.md](docs/HARDWARE.md)** and the wiring diagram. Test each part with its sketch in `firmware/tests/` before running the full system.

### 5.2 Firmware
1. Arduino IDE → **File → Preferences → Additional boards manager URLs**: `https://arduino.esp8266.com/stable/package_esp8266com_index.json`
2. **Tools → Board → Boards Manager** → install **esp8266**.
3. **Tools → Board → esp8266 → NodeMCU 1.0 (ESP-12E Module)**; select the CH340 port (install the CH340G driver if needed).
4. **Library Manager** → install **DHT sensor library** (Adafruit; accept "install all" for Adafruit Unified Sensor) and **ArduinoJson**.
5. In `firmware/fireguard_node/`, copy `secrets_example.h` → `secrets.h` and enter your WiFi name/password (2.4 GHz).
6. Check the options at the top of `config.h` match your wiring (`EXIT_SENSOR_ULTRASONIC`, `USE_EXTERNAL_LEDS`, `BUZZER_PASSIVE`).
7. Open `fireguard_node.ino`, click **Upload**, open the Serial Monitor at **115200 baud**. Expected output:
   ```
   === FireGuard Node (ESP8266) ===
   [WIFI] connected, IP 192.168.x.x, RSSI -55 dBm
   [CLOUD] connected
   [data] T=29.8 C  H=68 %  rise=0.1 C/min  flame=12  exit=152cm  motion=0  level=NORMAL
   ```

### 5.3 Cloud (to recreate the backend in your own Supabase project)
1. Create a free project at supabase.com (region: Southeast Asia / Singapore).
2. Open **SQL Editor**, paste the file in `supabase/migrations/` and run it.
3. In **Project Settings → API keys**, copy the project URL and the **publishable** key into `firmware/fireguard_node/config.h` and `web/index.html` (`CONFIG` at the top of the script).

### 5.4 Dashboard
- Open `web/index.html` in any browser — no build step. It connects to Supabase directly.
- `web/index.html?demo=1` runs a **simulated device** (scenario buttons: hair dryer, lighter, fire, blocked exit, person) — useful without hardware.
- Hosting: any static host. The live link above is a Render static site publishing the `web/` folder.

## 6. How to demonstrate

| Action | Expected result |
|---|---|
| Hair dryer on the DHT22 for ~30 s | WARNING ("temperature rising fast"), chirps, event logged |
| Infrared remote control pressed 10–30 cm in front of the flame sensor (safe stand-in for a flame) | DANGER, beeping, vent opens |
| Box in front of the ultrasonic sensor for longer than the exit-blocked delay (default 10 s) | WARNING "escape route blocked" |
| Press FLASH on the board / "Silence alarm" on the dashboard | Buzzer stops for 60 s, level and logging continue |
| Dashboard vent Open / Closed / Auto | Servo moves within ~10 s |

## 7. Team

| Name | Matric No. | Contributions |
|---|---|---|
| Gou Yuhan | 165325 | Project lead; hardware assembly and wiring; ESP8266 firmware; system integration |
| Wang Honghao | 165465 | Cloud backend (database schema, triggers, access control); dashboard development and deployment |
| Ren Shuobing | 165387 | Test planning and data analysis; SDG 11 analysis; technical report and demonstration video |
