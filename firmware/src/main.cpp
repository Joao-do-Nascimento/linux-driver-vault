#include "vault_crypto.h"
#include "vault_parser.h"
#include <Arduino.h>

// LED desta placa (GPIO 25) e LED padrão da outra placa (LED_BUILTIN, GPIO 2).
// Os dois pinos piscam juntos, então o firmware funciona nas duas placas.
#define LED_PIN_A 25
#define LED_PIN_B LED_BUILTIN

// A serial carrega o protocolo binario, entao nada de texto de debug nela.

unsigned long int ledDebounce = millis();
bool led = 0;

void setup() {
  Serial.begin(BAUDRATE);
  pinMode(LED_PIN_A, OUTPUT);
  pinMode(LED_PIN_B, OUTPUT);
  digitalWrite(LED_PIN_A, LOW);
  digitalWrite(LED_PIN_B, LOW);

  vault_crypto_init(); // carrega (ou gera) a chave AES na NVS
  vault_parser_init();
}

void loop() {
  vault_parser_poll(); // le e responde pacotes

  // Pisca o LED a cada 2 s sem bloquear (a sinalizacao por estado e a #13).
  if (millis() - ledDebounce >= 2000) {
    led = !led;
    digitalWrite(LED_PIN_A, led ? HIGH : LOW);
    digitalWrite(LED_PIN_B, led ? HIGH : LOW);
    ledDebounce = millis();
  }
}
