# FireGuard — Hardware Documentation

![Wiring diagram](images/wiring-diagram.svg)

## 1. Components

| # | Component | Qty | Role |
|---|-----------|-----|------|
| 1 | LoLin NodeMCU V3 (ESP8266, ESP-12E, CH340G USB) | 1 | Microcontroller with 2.4 GHz WiFi: reads sensors, runs the local risk logic, drives the alarm and vent, sends data to the cloud over HTTPS |
| 2 | DHT22 (AM2302) temperature & humidity module | 1 | Heat detection: fixed-temperature and **rate-of-rise** thresholds |
| 3 | IR flame sensor module, 4-pin (AO / DO / GND / VCC) | 1 | Detects open flame (760–1100 nm IR); analog output gives flame intensity |
| 4 | HC-SR04 ultrasonic distance sensor | 1 | Watches the escape corridor / fire exit for obstructions |
| 5 | PIR motion sensor (Cytron SN-PIR, HC-SR501 type) | 1 | Occupancy: were people near the hazard recently? |
| 6 | SG90 micro servo + horn | 1 | Opens a smoke-vent flap automatically |
| 7 | Buzzer module MH-FMD (low-level trigger) | 1 | Audible alarm |
| 8 | 5 mm LEDs (green, yellow) | 2 | Local status lights |
| 9 | Resistors, ~2.5 kΩ (red-green-red), all the same value | 7 | 2 in parallel per LED (current limiting); 3 as a 1 : 2 divider for the HC-SR04 echo (5 V → 3.3 V) |
| 10 | Mini breadboards, jumper wires, micro-USB cable | — | Prototyping and power |
| — | Onboard FLASH button (GPIO0) | — | Silences the alarm for 60 s (no wiring needed) |

## 2. Pin map

| NodeMCU pin | GPIO | Connected to | Power for that part |
|---|---|---|---|
| **D0** | 16 | Green LED (+) through 2 resistors in parallel | — |
| **D1** | 5 | DHT22 data (`out`) | DHT22 `+` → **3V** |
| **D2** | 4 | Servo signal (orange) | Servo red → **VU** (5 V) |
| **D3** | 0 | Onboard FLASH button | — |
| **D4** | 2 | Buzzer `I/O` | Buzzer VCC → **3V** |
| **D5** | 14 | HC-SR04 `Trig` | HC-SR04 VCC → **VU** (5 V) |
| **D6** | 12 | HC-SR04 `Echo` through one resistor; two more resistors in series from D6 to GND | — |
| **D7** | 13 | PIR `OUT` | PIR VCC → **VU** (5 V) |
| **RX** | 3 | Yellow LED (+) through 2 resistors in parallel. Serial runs TX-only, so the Serial Monitor still works | — |
| D8 | 15 | *Not used* — the D8 contact on our board was unreliable, so the yellow LED was moved to RX | — |
| **A0** | ADC | Flame sensor `AO` | Flame VCC → **3V** |
| **G** | — | All grounds (common GND bus) | — |

### Why these pins

- **Boot-strapping pins.** On the ESP8266, GPIO0 (D3) and GPIO2 (D4) must be HIGH and GPIO15 (D8) LOW at power-on, otherwise the board does not boot. The pin plan respects this: D3 is the onboard button (pulled up), D4 drives the *low-level-trigger* buzzer whose idle state is HIGH, and D8 is left unconnected.
- **RX as an output.** The ESP8266 has few free GPIOs. The firmware opens the serial port in TX-only mode (`Serial.begin(115200, SERIAL_8N1, SERIAL_TX_ONLY)`), which frees RX (GPIO3) for the yellow LED while the Serial Monitor keeps working. The LED may flicker during uploads; if an upload fails, unplug the RX wire for the upload.
- **Single ADC.** The ESP8266 has one analog input (A0, 0–3.3 V on the NodeMCU). It is used for the flame sensor's analog output, which gives an intensity value instead of just on/off, and lets the threshold be tuned remotely from the cloud.
- **Voltage levels.** ESP8266 GPIOs are 3.3 V. The HC-SR04 echo is a 5 V pulse, so it passes through a divider made of three equal resistors — R on top, 2R (two in series) to GND — giving 5 V × 2/3 ≈ 3.3 V. The flame sensor and buzzer are powered from 3.3 V so their outputs/inputs stay at 3.3 V levels. The PIR runs on 5 V but its output is 3.3 V.
- **TX left free** for the Serial Monitor; USB programming still works with the LED on RX.

## 3. Sensor selection justification

| Sensor | Why it was chosen for this smart-city application | Alternatives considered |
|---|---|---|
| **DHT22** | Heat is a defining fire signature. Commercial heat detectors commonly use two principles — a fixed temperature (typically around 57 °C) and a **rate of rise** (typically around 8 °C per minute). The DHT22 (±0.5 °C, 0.1 °C resolution) supports both, and its humidity reading adds context (humidity drops sharply near a fire). Safe to demonstrate with a hair dryer. | DHT11 (±2 °C, 1 °C steps: too coarse for rate-of-rise); thermistor (needs the single ADC, which is used by the flame sensor) |
| **IR flame sensor** | Responds to flame within milliseconds, much faster than heat reaching a temperature sensor. Requiring **flame AND heat** for the highest level means two independent physical principles must agree, which cuts false alarms (sunlight or a lamp may trigger the IR sensor; a hot day may trigger the heat sensor). | Smoke sensor (MQ-2) was not available; camera-based detection (too costly and power hungry for a node) |
| **HC-SR04 ultrasonic** | Blocked fire exits and corridors cluttered with stored items are a common hazard in high-density housing. Ultrasonic ranging detects a *stationary* obstruction regardless of colour or lighting and reports a distance, which is logged and plotted. | IR obstacle module (short range 2–30 cm, affected by surface colour; kept as a fallback, see `EXIT_SENSOR_ULTRASONIC 0`); PIR (only detects motion, cannot see a parked object) |
| **PIR** | Tells responders whether **people were recently near the hazard**, so alerts can be prioritised ("people may still be in the corridor"). Low power, no camera, so no privacy concerns. | Camera (privacy, cost); ultrasonic people counting (unreliable) |
| **SG90 servo** | Demonstrates an automatic physical response: opening a smoke-vent flap at DANGER/FIRE, overridable remotely. | DC fan (needs a transistor driver, not available); relay + real fan (mains wiring, out of scope) |
| **Buzzer + LEDs** | Local alarm that works even if WiFi or the cloud is down (edge resilience). | — |

### Limitations

- The DHT22 responds in seconds, not milliseconds, and is not rated for direct flame exposure.
- The IR flame sensor can react to strong sunlight or halogen lamps; this is mitigated by the threshold (adjustable from the dashboard) and by requiring heat for the FIRE level.
- There is no smoke sensor in this prototype, so a smouldering fire without heat or flame is not detected. An MQ-2 or photoelectric smoke sensor is the first planned addition.
- This is a teaching prototype, not a certified fire-alarm system (e.g. to EN 54).

## 4. Hardware setup guide

1. **Unplug USB.** Do all wiring with the board unpowered.
2. **Make three power buses** on a mini breadboard (each vertical 5-hole column is connected inside):
   - one column for **5 V** — wire from the board's **VU** pin,
   - one column for **3.3 V** — wire from a **3V** pin,
   - one or two columns for **GND** — wire from a **G** pin (join two columns with a short wire if you need more holes).
3. Wire each module as in the pin map and diagram. Recommended order, testing each one with its sketch in `firmware/tests/` before adding the next:
   1. LEDs + buzzer → `01_leds_buzzer_test`
   2. DHT22 → `02_dht22_test`
   3. Flame sensor → `03_flame_test`
   4. HC-SR04 with divider → `04_ultrasonic_test`
   5. PIR → `05_pir_test` (allow ~60 s warm-up)
   6. Servo → `06_servo_test`
   7. WiFi + cloud → `07_wifi_cloud_test`
4. **PIR knobs:** turn the time-delay knob (Tx) fully anticlockwise (~3 s) and set sensitivity (Sx) to about the middle.
5. **Flame sensor:** its blue potentiometer only affects the unused DO pin; the analog threshold is set in software/dashboard.
6. **Servo:** fit a horn and tape a small piece of card to it as the vent flap. 0° = closed, 90° = open.
7. **Power:** the whole node runs from the micro-USB port (computer or a 5 V phone charger). If the board resets when the servo moves, use a shorter/better cable or a 5 V charger.

## 5. Arduino IDE configuration

| Setting | Value |
|---|---|
| Board package | **esp8266 by ESP8266 Community** (3.1.x). Boards Manager URL: `https://arduino.esp8266.com/stable/package_esp8266com_index.json` |
| Board | **NodeMCU 1.0 (ESP-12E Module)** |
| Upload speed | 115200 (use 921600 for faster uploads if it works) |
| CPU frequency | 160 MHz recommended (faster HTTPS handshakes) |
| Port | the CH340 port (install the CH340G driver if no port appears) |
| Serial Monitor | **115200 baud** (the "9600" printed on the board is for the factory Lua firmware) |
| Libraries | **DHT sensor library** (Adafruit) + **Adafruit Unified Sensor**, **ArduinoJson** 7.x |
