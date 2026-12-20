/*
 * Test 01 — LEDs + buzzer   (board: NodeMCU 1.0 (ESP-12E Module), Serial Monitor 115200)
 *
 * Wiring:  green LED  D0 -> resistor(s) -> LED long leg (+), short leg (-) -> G
 *          yellow LED RX -> resistor(s) -> LED long leg (+), short leg (-) -> G
 *          (RX = GPIO3; Serial runs TX-only so the Serial Monitor still works)
 *          buzzer     VCC -> 3V,  GND -> G,  I/O -> D4
 *
 * What you should see / hear, repeating:
 *   1. green LED on, 2. yellow LED on
 *   3. "MODE A" : pin held LOW for 1 s   -> an ACTIVE buzzer beeps here
 *   4. "MODE B" : 2 kHz tone for 1 s     -> a PASSIVE buzzer beeps here
 * Whichever mode gives a clean beep tells you the buzzer type:
 *   only MODE B beeps  -> keep  #define BUZZER_PASSIVE 1  in config.h
 *   MODE A beeps       -> set   #define BUZZER_PASSIVE 0  in config.h
 */
const int LED_GREEN = D0, LED_YELLOW = 3 /* RX pin */, BUZZ = D4;

void buzzOff() { noTone(BUZZ); digitalWrite(BUZZ, HIGH); }   // low-level trigger: HIGH = off

void setup() {
  pinMode(BUZZ, OUTPUT);
  buzzOff();
  Serial.begin(115200, SERIAL_8N1, SERIAL_TX_ONLY);   // frees RX for the LED
  pinMode(LED_GREEN, OUTPUT);
  pinMode(LED_YELLOW, OUTPUT);
  Serial.println("\nTest 01: LEDs + buzzer");
}

void loop() {
  Serial.println("green LED");  digitalWrite(LED_GREEN, HIGH);  delay(1000); digitalWrite(LED_GREEN, LOW);
  Serial.println("yellow LED"); digitalWrite(LED_YELLOW, HIGH); delay(1000); digitalWrite(LED_YELLOW, LOW);

  Serial.println("MODE A: pin LOW (active buzzer test)");
  digitalWrite(BUZZ, LOW);  delay(1000);  buzzOff();  delay(700);

  Serial.println("MODE B: 2 kHz tone (passive buzzer test)");
  tone(BUZZ, 2000);         delay(1000);  buzzOff();  delay(1500);
}
