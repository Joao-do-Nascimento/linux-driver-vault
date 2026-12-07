#include "../common/vault_protocol.h"
#include "serial_controller.hpp"
#include "vault_auth.h"
#include "vault_crypto.h"
#include <Arduino.h>

// A serial carrega o protocolo binario, entao nada de texto de debug nela.

void setup() {
  Serial.begin(BAUDRATE);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);

  vault_crypto_init(); // carrega (ou gera) a chave AES na NVS
  vault_auth_reset();  // sessao comeca nao autenticada
}

void loop() {
  handle_serial_rx(); // le, valida e responde pacotes
}
