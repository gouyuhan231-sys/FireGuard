/*
 * Test 03 — IR flame sensor (analog)   (Serial Monitor 115200)
 *
 * Wiring:  flame VCC -> 3V (NOT 5V: A0 must stay below 3.3 V),  GND -> G,
 *          AO -> A0.   (DO is not needed.)
 *
 * The sensor's AO is high with no flame and drops when it sees a flame.
 * flame_level = 1023 - raw, so bigger = stronger flame.
 * Expect: no flame -> small flame_level (roughly 0-100)
 *         lighter flame 20-50 cm in front -> flame_level jumps up (hundreds)
 *         (safe indoor stand-in: press any button of an IR TV/AC remote
 *          10-30 cm in front; we measured 349-813)
 * Pick a flame_threshold between the two (default 300); you can change it
 * later from the dashboard without re-uploading.
 * Safety: keep the lighter short, away from paper, cloth and wires.
 */
void setup() {
  Serial.begin(115200);
  Serial.println("\nTest 03: flame sensor");
}

void loop() {
  long sum = 0;
  for (int i = 0; i < 8; i++) { sum += analogRead(A0); delay(5); }
  int raw = sum / 8;
  int level = 1023 - raw;
  Serial.printf("raw A0 = %4d   flame_level = %4d   %s\n", raw, level,
                level >= 300 ? "<-- FLAME (default threshold 300)" : "");
  delay(300);
}
