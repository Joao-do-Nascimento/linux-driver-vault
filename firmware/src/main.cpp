#include "../common/vault_protocol.h"
#include "serial_controller.hpp"
#include "vault_auth.h"
#include "vault_crypto.h"
#include "vault_led.h"
#include <Arduino.h>

// A serial carrega o protocolo binario, entao nada de texto de debug nela.

void setup() {
  Serial.begin(BAUDRATE);
  vault_led_init(); // comeca piscando lento (sem sessao)

  vault_crypto_init(); // carrega (ou gera) a chave AES na NVS
  vault_auth_reset();  // sessao comeca nao autenticada
}

void loop() {
  handle_serial_rx(); // le, valida e responde pacotes
  vault_led_update(); // aplica o padrao do LED sem bloquear
}
