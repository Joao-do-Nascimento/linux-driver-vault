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

// Estado da sessao. Volta ao padrao quando a ESP reinicia (abrir a serial USB
// reinicia a placa por causa do DTR/RTS).
static bool authenticated = false;
static uint8_t active_slot = 0;

// Monta e envia a resposta com o mesmo cmd da requisicao.
// 'payload' pode ser NULL quando a resposta nao tem dados.
static void send_response(uint8_t cmd, uint8_t status, uint8_t slot,
                          const uint8_t *payload, size_t payload_len) {
  struct vault_packet tx;
  clear_packet(&tx); // bytes nao usados do payload ficam em 0x00

  tx.magic = VAULT_MAGIC;
  tx.cmd = cmd;
  tx.status = status;
  tx.slot = slot;
  if (payload && payload_len <= sizeof(tx.payload))
    memcpy(tx.payload, payload, payload_len);
  tx.checksum = vault_calc_checksum(&tx);

  send_serial_packet(&tx);
}

// HANDSHAKE (nivel 1): marca a sessao como autenticada.
// O desafio com segredo e a issue #10.
static void handle_handshake(const struct vault_packet *pkt) {
  authenticated = true;
  send_response(pkt->cmd, VAULT_OK, 0, NULL, 0);
}

// SET_SLOT: seleciona o slot ativo.
static void handle_set_slot(const struct vault_packet *pkt) {
  if (!authenticated) {
    send_response(pkt->cmd, VAULT_ERR_AUTH, pkt->slot, NULL, 0);
    return;
  }
  if (pkt->slot >= VAULT_SLOTS) {
    send_response(pkt->cmd, VAULT_ERR_SLOT, pkt->slot, NULL, 0);
    return;
  }
  active_slot = pkt->slot;
  send_response(pkt->cmd, VAULT_OK, active_slot, NULL, 0);
}

// STATUS: devolve o bitmask de slots ocupados (2 bytes, little-endian).
static void handle_status(const struct vault_packet *pkt) {
  uint16_t occupied_mask = 0; // TODO(#11): preencher com o mapa real da NVS
  send_response(pkt->cmd, VAULT_OK, active_slot, (const uint8_t *)&occupied_mask,
                sizeof(occupied_mask));
}

// WRITE, READ, DELETE e CLEAR dependem da NVS (#11).
static void handle_data_command(const struct vault_packet *pkt) {
  if (!authenticated) {
    send_response(pkt->cmd, VAULT_ERR_AUTH, pkt->slot, NULL, 0);
    return;
  }
  // TODO(#11): gravar/ler/remover/limpar usando vault_encrypt/vault_decrypt.
  send_response(pkt->cmd, VAULT_ERR_INVALID, pkt->slot, NULL, 0);
}

void process_serial_packet(const struct vault_packet *pkt) {
  // CRC invalido: avisa o host em vez de ignorar.
  if (pkt->checksum != vault_calc_checksum(pkt)) {
    send_response(pkt->cmd, VAULT_ERR_CHECKSUM, pkt->slot, NULL, 0);
    return;
  }

  // Pisca/inverte o LED integrado sempre que chegar um pacote integro!
  digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));

  // Despacha por comando.
  switch (pkt->cmd) {
  case VAULT_CMD_HANDSHAKE:
    handle_handshake(pkt);
    break;
  case VAULT_CMD_SET_SLOT:
    handle_set_slot(pkt);
    break;
  case VAULT_CMD_STATUS:
    handle_status(pkt);
    break;
  case VAULT_CMD_WRITE:
  case VAULT_CMD_READ:
  case VAULT_CMD_DELETE:
  case VAULT_CMD_CLEAR:
    handle_data_command(pkt);
    break;
  default: // comando desconhecido
    send_response(pkt->cmd, VAULT_ERR_INVALID, pkt->slot, NULL, 0);
    break;
  }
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
