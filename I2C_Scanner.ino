/*
 * I2C Scanner - diagnose DS3231 / LCD not responding
 * Upload this alone first, open Serial Monitor at 115200 baud
 */

#include <Wire.h>

void setup() {
  Wire.begin();
  Serial.begin(115200);
  delay(1000);
  Serial.println("I2C Scanner starting...");
}

void loop() {
  byte count = 0;
  Serial.println("Scanning...");

  for (byte addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    byte error = Wire.endTransmission();

    if (error == 0) {
      Serial.print("Device found at 0x");
      if (addr < 16) Serial.print("0");
      Serial.println(addr, HEX);
      count++;
    }
  }

  if (count == 0) {
    Serial.println("No I2C devices found - check wiring/power/pull-ups");
  } else {
    Serial.print(count);
    Serial.println(" device(s) found");
  }

  delay(3000);
}
