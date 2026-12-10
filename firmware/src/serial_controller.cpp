#include "serial_controller.hpp"
#include "vault_auth.h"
#include "vault_led.h"
#include "vault_protocol.h"
#include "vault_storage.h"
#include <Arduino.h>

static struct vault_packet rxPacket;
static size_t rxIndex = 0;
static unsigned long lastRxByteTime = 0;

static const unsigned long RX_TIMEOUT_MS = 500;

void send_serial_packet(const struct vault_packet *pkt) {
  Serial.write((const uint8_t *)pkt, sizeof(struct vault_packet));
}

// Slot ativo. A autenticacao fica em vault_auth e volta ao padrao quando a ESP
// reinicia (abrir a serial USB reinicia a placa por causa do DTR/RTS).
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

  // Toda resposta com falha vira as 3 piscadas de erro no LED.
  if (status != VAULT_OK)
    vault_led_error();
}

// HANDSHAKE: desafio e resposta com HMAC (ver vault_auth.h).
static void handle_handshake(const struct vault_packet *pkt) {
  uint8_t resp[VAULT_NONCE_SIZE];
  size_t resp_len;
  uint8_t status = vault_auth_handshake(pkt->payload, resp, &resp_len);
  send_response(pkt->cmd, status, 0, resp, resp_len);
}

// SET_SLOT: seleciona o slot ativo.
static void handle_set_slot(const struct vault_packet *pkt) {
  if (!vault_auth_is_authenticated()) {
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
  uint16_t occupied_mask = vault_storage_occupied_mask();
  send_response(pkt->cmd, VAULT_OK, active_slot, (const uint8_t *)&occupied_mask,
                sizeof(occupied_mask));
}

// WRITE, READ, DELETE e CLEAR: operam no slot informado no pacote e usam a NVS
// (vault_storage), que cifra e decifra os dados.
static void handle_data_command(const struct vault_packet *pkt) {
  if (!vault_auth_is_authenticated()) {
    send_response(pkt->cmd, VAULT_ERR_AUTH, pkt->slot, NULL, 0);
    return;
  }

  vault_led_operation();

  struct vault_entry entry;
  uint8_t status;

  switch (pkt->cmd) {
  case VAULT_CMD_WRITE:
    transform_payload_to_entry(&entry, pkt->payload);
    status = vault_storage_write(pkt->slot, &entry);
    send_response(pkt->cmd, status, pkt->slot, NULL, 0);
    break;
  case VAULT_CMD_READ:
    status = vault_storage_read(pkt->slot, &entry);
    if (status == VAULT_OK)
      send_response(pkt->cmd, status, pkt->slot, (const uint8_t *)&entry,
                    sizeof(entry));
    else
      send_response(pkt->cmd, status, pkt->slot, NULL, 0);
    break;
  case VAULT_CMD_DELETE:
    status = vault_storage_delete(pkt->slot);
    send_response(pkt->cmd, status, pkt->slot, NULL, 0);
    break;
  default: // VAULT_CMD_CLEAR
    status = vault_storage_clear();
    send_response(pkt->cmd, status, 0, NULL, 0);
    break;
  }

  // Nunca deixa a senha em texto claro na RAM da pilha depois de usar.
  memset(&entry, 0, sizeof(entry));
}

void process_serial_packet(const struct vault_packet *pkt) {
  // CRC invalido: avisa o host em vez de ignorar.
  if (pkt->checksum != vault_calc_checksum(pkt)) {
    send_response(pkt->cmd, VAULT_ERR_CHECKSUM, pkt->slot, NULL, 0);
    return;
  }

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

  // O handshake pode abrir ou derrubar a sessao: o LED acompanha.
  vault_led_set_authenticated(vault_auth_is_authenticated());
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
