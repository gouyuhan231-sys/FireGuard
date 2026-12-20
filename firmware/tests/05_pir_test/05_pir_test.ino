/*
 * Test 05 — PIR motion sensor (occupancy)   (Serial Monitor 115200)
 *
 * Wiring:  PIR VCC -> VU (5V),  GND -> G,  OUT -> D7
 *          (the PIR's output is 3.3 V, safe for the ESP8266)
 *
 * After power-on the PIR needs about 1 minute to settle — ignore that time.
 * Expect: "MOTION" when you wave your hand / walk in front of it,
 *         "no motion" a few seconds after you stop.
 * On the PIR there are two orange knobs: "Tx" (hold time, turn fully
 * anticlockwise = shortest ~3 s) and "Sx" (sensitivity / range).
 */
const int PIR = D7;

void setup() {
  Serial.begin(115200);
  pinMode(PIR, INPUT);
  Serial.println("\nTest 05: PIR (wait ~60 s after power-on)");
}

void loop() {
  static int last = -1;
  int v = digitalRead(PIR);
  if (v != last) {
    Serial.printf("[%lus] %s\n", millis() / 1000, v ? "MOTION" : "no motion");
    last = v;
  }
  delay(100);
}
