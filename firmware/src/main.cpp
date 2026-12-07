#include "../common/vault_protocol.h"
#include "serial_controller.hpp"
#include <Arduino.h>

// A serial carrega o protocolo binario, entao nada de texto de debug nela.

void setup() {
  Serial.begin(BAUDRATE);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);
}

void loop() {
  handle_serial_rx(); // le, valida e responde pacotes
}
