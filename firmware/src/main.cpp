#include <Arduino.h>

// put function declarations here:
int myFunction(int, int);
unsigned long int debounce = millis();

void setup() {
  Serial.begin(9600);
}

void loop() {
  if (millis() - debounce >= 1000) {
    Serial.println("Hello World, ESP32!");
    debounce = millis();
  }
}

// put function definitions here:
int myFunction(int x, int y) {
  return x + y;
}
