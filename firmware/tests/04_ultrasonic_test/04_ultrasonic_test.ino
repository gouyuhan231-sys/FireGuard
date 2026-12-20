/*
 * Test 04 — HC-SR04 ultrasonic (escape route)   (Serial Monitor 115200)
 *
 * Wiring:  HC-SR04 VCC -> VU (5V from USB),  GND -> G,  TRIG -> D5
 *          ECHO -> 1k resistor -> D6,  and D6 -> 2k resistor -> G
 *          (or 10k / 20k: the divider turns the 5V echo into ~3.3V)
 *
 * Expect: distance to the wall/table in cm; put a box in front of it and the
 * number should drop. Check with a ruler (+/- 1-2 cm is normal).
 * "no echo" = nothing in range, or check VCC is on VU (5V) and the divider.
 */
const int TRIG = D5, ECHO = D6;

void setup() {
  Serial.begin(115200);
  pinMode(TRIG, OUTPUT);
  pinMode(ECHO, INPUT);
  Serial.println("\nTest 04: ultrasonic");
}

void loop() {
  digitalWrite(TRIG, LOW);  delayMicroseconds(2);
  digitalWrite(TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(TRIG, LOW);
  unsigned long us = pulseIn(ECHO, HIGH, 25000UL);
  if (us == 0) Serial.println("no echo");
  else {
    float cm = us * 0.0343 / 2.0;
    Serial.printf("distance = %.1f cm %s\n", cm, cm < 40 ? "<-- obstructed (< 40 cm)" : "");
  }
  delay(400);
}
