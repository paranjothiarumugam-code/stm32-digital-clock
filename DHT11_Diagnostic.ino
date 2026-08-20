/*
 * DHT11 diagnostic - run this alone, open Serial Monitor at 115200 baud
 * Confirms whether DHT11 is readable at all before blaming the main sketch
 */

#include <DHT.h>

#define DHT_PIN  PA4
#define DHT_TYPE DHT11

DHT dht(DHT_PIN, DHT_TYPE);

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("DHT11 diagnostic starting...");
  pinMode(DHT_PIN, INPUT_PULLUP); // helps if module lacks its own pull-up
  dht.begin();
}

void loop() {
  delay(2500); // DHT11 needs >=1s between reads, using 2.5s to be safe

  float h = dht.readHumidity();
  float t = dht.readTemperature();

  if (isnan(h) || isnan(t)) {
    Serial.println("Read FAILED - check wiring, pull-up, power, or pin number");
  } else {
    Serial.print("Temp: ");
    Serial.print(t);
    Serial.print(" C   Humidity: ");
    Serial.print(h);
    Serial.println(" %");
  }
}
