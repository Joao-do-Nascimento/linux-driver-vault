#include "../common/vault_protocol.h"
#include "serial_controller.hpp"
#include <Arduino.h>

unsigned long int debounce = millis();
unsigned long int ledDebounce = millis();
bool led = 0;
char message[50];
vault_packet vp;
vault_entry ve;

void setup() {
  Serial.begin(BAUDRATE);
  build_entry(&ve, "GitHub", "João Nascimento", "TesteSenha12345$%&)Senhaultracomplexa");
  build_packet(&vp, VAULT_CMD_WRITE, VAULT_OK, 1, &ve);
}

void loop() {
  handle_serial_rx();
  if (millis() - debounce >= 1000) {
    send_serial_packet(&vp);
    Serial.println("");
    debounce = millis();
  }
}
