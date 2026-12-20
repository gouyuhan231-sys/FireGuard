/*
 * Test 02 — DHT22 temperature & humidity   (Serial Monitor 115200)
 * Library: "DHT sensor library" by Adafruit (+ "Adafruit Unified Sensor")
 *
 * Wiring:  DHT22 (+ / VCC) -> 3V,  (- / GND) -> G,  (out / DAT) -> D1
 *
 * Expect: room temperature (about 25-33 C) and humidity every 2 s.
 * Then blow warm air at it with a hair dryer (from ~20 cm): temperature
 * should climb several degrees within a minute. Write down the values —
 * they help you choose temp_warn / rise thresholds for the demo.
 * "Failed to read" every time = check the data wire and the 3V/G pins.
 */
#include <DHT.h>
DHT dht(D1, DHT22);

void setup() {
  Serial.begin(115200);
  dht.begin();
  Serial.println("\nTest 02: DHT22");
}

void loop() {
  delay(2000);
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (isnan(t) || isnan(h)) { Serial.println("Failed to read from DHT22"); return; }
  Serial.printf("temperature = %.1f C   humidity = %.1f %%\n", t, h);
}
