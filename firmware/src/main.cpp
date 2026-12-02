#include <Arduino.h>

// LED desta placa (GPIO 25) e LED padrão da outra placa (LED_BUILTIN, GPIO 2).
// Os dois pinos piscam juntos, então o firmware funciona nas duas placas.
#define LED_PIN_A 25
#define LED_PIN_B LED_BUILTIN

// put function declarations here:
int myFunction(int, int);

unsigned long int debounce = millis();
unsigned long int ledDebounce = millis();
bool led = 0;

void setup() {
  Serial.begin(9600);
  pinMode(LED_PIN_A, OUTPUT);
  pinMode(LED_PIN_B, OUTPUT);
  digitalWrite(LED_PIN_A, LOW);
  digitalWrite(LED_PIN_B, LOW);
}

void loop() {

  if (millis() - ledDebounce >= 2000) {
    led = !led;
    digitalWrite(LED_PIN_A, led ? HIGH : LOW);
    digitalWrite(LED_PIN_B, led ? HIGH : LOW);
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
