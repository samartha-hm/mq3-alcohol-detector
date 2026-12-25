/*
 * I2C Address Scanner — Arduino Nano
 * -----------------------------------
 * Verifies your 16x2 I2C LCD backpack connection and prints its address
 * (commonly 0x27 for PCF8574 or 0x3F for PCF8574A).
 *
 * Wiring:
 *   LCD VCC -> 5V
 *   LCD GND -> GND
 *   LCD SDA -> A4
 *   LCD SCL -> A5
 */

#include <Arduino.h>
#include <Wire.h>

void setup() {
  Wire.begin();
  Serial.begin(9600);
  delay(500);
  Serial.println(F("=== I2C Scanner (Arduino Nano: SDA=A4, SCL=A5) ==="));
}

void loop() {
  uint8_t found = 0;

  Serial.println(F("Scanning I2C bus..."));
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    uint8_t err = Wire.endTransmission();

    if (err == 0) {
      Serial.print(F("  Found device at 0x"));
      if (addr < 16) Serial.print('0');
      Serial.print(addr, HEX);
      if (addr == 0x27) Serial.print(F("  (typical PCF8574 LCD backpack)"));
      if (addr == 0x3F) Serial.print(F("  (typical PCF8574A LCD backpack)"));
      Serial.println();
      found++;
    } else if (err == 4) {
      Serial.print(F("  Unknown bus error at 0x"));
      if (addr < 16) Serial.print('0');
      Serial.println(addr, HEX);
    }
  }

  if (found == 0) {
    Serial.println(F("  No I2C devices found! Check VCC=5V, GND, SDA=A4, SCL=A5."));
  } else {
    Serial.print(F("Scan complete. Devices found: "));
    Serial.println(found);
  }
  Serial.println();
  delay(3000);
}
