#include "serial_controller.hpp"
#include "vault_protocol.h"
#include <Arduino.h>

static struct vault_packet rxPacket;
static size_t rxIndex = 0;
static unsigned long lastRxByteTime = 0;

static const unsigned long RX_TIMEOUT_MS = 500;

void send_serial_packet(const struct vault_packet *pkt) {
  Serial.write((const uint8_t *)pkt, sizeof(struct vault_packet));
}

void process_serial_packet(const struct vault_packet *pkt) {
  if (pkt->checksum != vault_calc_checksum(pkt)) {
    // TODO
    return;
  }

  // Pisca/inverte o LED integrado sempre que chegar um pacote integro!
  digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));

  // TODO: switch (pkt->cmd) -> HANDSHAKE, SET_SLOT, WRITE, READ...
}

void handle_serial_rx() {
  uint8_t *rxBuf = (uint8_t *)&rxPacket;

  // Se um pacote ficou incompleto por mais de 500ms, zera para nao dessincronizar
  if (rxIndex > 0 && (millis() - lastRxByteTime > RX_TIMEOUT_MS)) {
    rxIndex = 0;
  }

  while (Serial.available() > 0) {
    uint8_t b = (uint8_t)Serial.read();
    lastRxByteTime = millis();

    // Fase 1: sincronizar nos 4 bytes do VAULT_MAGIC (0x31, 0x54, 0x4C, 0x56)
    if (rxIndex < sizeof(uint32_t)) {
      uint8_t expected = (uint8_t)((VAULT_MAGIC >> (8 * rxIndex)) & 0xFFU);
      if (b == expected) {
        rxBuf[rxIndex++] = b;
      } else if (b == (uint8_t)(VAULT_MAGIC & 0xFFU)) {
        rxBuf[0] = b; // Ja aproveita se este byte for o inicio de um novo magic
        rxIndex = 1;
      } else {
        rxIndex = 0;
      }
      continue;
    }

    // Fase 2: acumular o restante ate fechar sizeof(struct vault_packet) (348 B)
    rxBuf[rxIndex++] = b;

    if (rxIndex == sizeof(struct vault_packet)) {
      process_serial_packet(&rxPacket);
      rxIndex = 0;
    }
  }
}
