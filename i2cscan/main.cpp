#include <Arduino.h>
#include <Wire.h>
// I2C scan on SDA=8, SCL=9. OLED normally shows as 0x3C.
void setup() {
  Serial.begin(115200);
  delay(3000);
  Wire.begin(8, 9);
}
void loop() {
  int found = 0;
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { Serial.printf("FOUND device at 0x%02X\n", a); found++; }
  }
  if (!found) Serial.println("NOTHING found. Check OLED wires / ESP pin contact.");
  Serial.println("---");
  delay(2000);
}
