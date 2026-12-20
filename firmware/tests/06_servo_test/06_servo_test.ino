/*
 * Test 06 — SG90 servo (smoke vent)   (Serial Monitor 115200)
 *
 * Wiring:  servo brown -> G,  red -> VU (5V),  orange -> D2
 *
 * Expect: the arm swings to 0 deg (vent closed), then 90 deg (vent open),
 * every 2 seconds. Fit a servo horn and tape a piece of card on it as the
 * "vent flap" for the demo.
 * If the board restarts when the servo moves, the USB port can't supply
 * enough current: use a better USB cable / port or a 5V phone charger.
 */
#include <Servo.h>
Servo vent;

void setup() {
  Serial.begin(115200);
  Serial.println("\nTest 06: servo");
}

void loop() {
  int angles[] = { 0, 90 };
  for (int a : angles) {
    Serial.printf("vent -> %d deg (%s)\n", a, a ? "OPEN" : "CLOSED");
    vent.attach(D2, 500, 2400);
    vent.write(a);
    delay(700);
    vent.detach();          // no jitter, less current while idle
    delay(1300);
  }
}
