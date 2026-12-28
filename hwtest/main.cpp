#include <Arduino.h>
// Hardware test. Blue LED on the board (GPIO8) blinks = board + code OK.
// Blue LED stays ON while touch is pressed = touch OK. Buzzer (GPIO7) beeps with the blink.
#define PIN_BUZZ 7
#define PIN_TOUCH 3
#define PIN_LED 8
void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUZZ, OUTPUT);
  pinMode(PIN_TOUCH, INPUT);
  pinMode(PIN_LED, OUTPUT);
}
void loop() {
  for (int i = 0; i < 10; i++) {            // 0.5 s phase
    bool t = digitalRead(PIN_TOUCH) == HIGH;
    digitalWrite(PIN_LED, t ? LOW : LOW);   // LED on (active low)
    digitalWrite(PIN_BUZZ, HIGH);
    delay(50);
  }
  for (int i = 0; i < 10; i++) {            // 0.5 s phase
    bool t = digitalRead(PIN_TOUCH) == HIGH;
    digitalWrite(PIN_LED, t ? LOW : HIGH);  // LED off unless touched
    digitalWrite(PIN_BUZZ, LOW);
    delay(50);
  }
}
