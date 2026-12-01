#include <Arduino.h>

// put function declarations here:
int myFunction(int, int);

unsigned long int debounce = millis();
unsigned long int ledDebounce = millis();
bool led = 0;

void setup() {
  Serial.begin(9600);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);
}

void loop() {

  if (millis() - ledDebounce >= 2000) {
    led = !led;
    digitalWrite(LED_BUILTIN, led ? HIGH : LOW);
    ledDebounce = millis();
  }

  if (millis() - debounce >= 1000) {
    Serial.println("Hello World, ESP32!");
    debounce = millis();
  }
}

// put function definitions here:
int myFunction(int x, int y) {
  return x + y;
}
