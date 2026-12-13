/* SPDX-License-Identifier: GPL-2.0 */
#ifndef VAULT_PROTOCOL_H
#define VAULT_PROTOCOL_H

#ifdef __KERNEL__
/* Bibliotecas exclusivas do kernel Linux */
#include <linux/stddef.h>
#include <linux/string.h>
#include <linux/types.h>
#else
/* Bibliotecas padrao para espaco de usuario e firmware ESP32 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#endif

#define BAUDRATE 115200

#define VAULT_ENTRY_LABEL_SIZE 40
#define VAULT_ENTRY_USERNAME_SIZE 40
#define VAULT_ENTRY_PASSWORD_SIZE 256

#define VAULT_SLOTS 16
#define VAULT_MAGIC 0x564C5431U /* "VLT1" em ASCII */
#define VAULT_RX_TIMEOUT 500    /* Timeout padrao de recepcao parcial em ms */

/**
 * struct vault_entry - Credencial armazenada em um slot do cofre (336 bytes).
 * @label: Identificador ou servico da credencial (string terminada em '\0').
 * @username: Nome de usuario ou e-mail (string terminada em '\0').
 * @password: Senha associada (string terminada em '\0').
 */
struct __attribute__((packed)) vault_entry {
  char label[VAULT_ENTRY_LABEL_SIZE];
  char username[VAULT_ENTRY_USERNAME_SIZE];
  char password[VAULT_ENTRY_PASSWORD_SIZE];
};

/**
 * struct vault_packet - Frame binario fixo trocado via UART (346 bytes, LE).
 * @magic: Assinatura do protocolo (sempre VAULT_MAGIC = 0x564C5431).
 * @cmd: Codigo do comando (enum VAULT_COMMAND).
 * @status: 0x00 na requisicao; codigo de resposta (enum VAULT_STATUS) na volta.
 * @slot: Indice do slot alvo (0..VAULT_SLOTS - 1), ou 0 quando nao aplicavel.
 * @reserved: Byte reservado para alinhamento; sempre 0x00.
 * @payload: Carga util de 336 bytes (credencial, nonce, HMAC ou bitmask).
 * @checksum: CRC-16/CCITT-FALSE calculado sobre os bytes 0..343.
 */
struct __attribute__((packed)) vault_packet {
  uint32_t magic;
  uint8_t cmd;
  uint8_t status;
  uint8_t slot;
  uint8_t reserved;
  uint8_t payload[sizeof(struct vault_entry)];
  uint16_t checksum;
};

/**
 * enum VAULT_COMMAND - Comandos suportados pelo protocolo serial.
 * @VAULT_CMD_HANDSHAKE: Autenticacao desafio-resposta (HMAC-SHA256).
 * @VAULT_CMD_SET_SLOT: Seleciona o slot ativo para gravacoes subsequentes.
 * @VAULT_CMD_WRITE: Grava/criptografa uma credencial no slot informado.
 * @VAULT_CMD_READ: Le/descriptografa a credencial do slot informado.
 * @VAULT_CMD_DELETE: Remove a credencial do slot informado.
 * @VAULT_CMD_CLEAR: Apaga todas as credenciais do cofre.
 * @VAULT_CMD_STATUS: Retorna a bitmask de slots ocupados.
 */
enum VAULT_COMMAND {
  VAULT_CMD_HANDSHAKE = 0x00,
  VAULT_CMD_SET_SLOT = 0x01,
  VAULT_CMD_WRITE = 0x02,
  VAULT_CMD_READ = 0x03,
  VAULT_CMD_DELETE = 0x04,
  VAULT_CMD_CLEAR = 0x05,
  VAULT_CMD_STATUS = 0x06
};

/**
 * enum VAULT_STATUS - Codigos de resposta retornados pela ESP32.
 * @VAULT_OK: Operacao concluida com sucesso.
 * @VAULT_ERR_AUTH: Sessao nao autenticada ou falha no handshake.
 * @VAULT_ERR_SLOT: Indice de slot fora da faixa valida (0..15).
 * @VAULT_ERR_EMPTY: Slot consultado ou removido esta vazio.
 * @VAULT_ERR_FULL: Cofre sem espaco disponivel para gravacao.
 * @VAULT_ERR_CHECKSUM: CRC-16 recebido diverge do calculado.
 * @VAULT_ERR_INVALID: Comando desconhecido, parametro invalido ou erro interno.
 */
enum VAULT_STATUS {
  VAULT_OK = 0x00,
  VAULT_ERR_AUTH = 0x01,
  VAULT_ERR_SLOT = 0x02,
  VAULT_ERR_EMPTY = 0x03,
  VAULT_ERR_FULL = 0x04,
  VAULT_ERR_CHECKSUM = 0x05,
  VAULT_ERR_INVALID = 0x06
};

/**
 * vault_calc_checksum() - Calcula o CRC-16/CCITT-FALSE de um pacote.
 * @pkt: Pacote sobre o qual o checksum sera calculado (bytes 0..343).
 *
 * Context: Qualquer contexto.
 * Return: Valor CRC-16 de 16 bits.
 */
static inline uint16_t vault_calc_checksum(const struct vault_packet *pkt) {
  const uint8_t *bytes = (const uint8_t *)pkt;
  size_t len = offsetof(struct vault_packet, checksum);
  uint16_t crc = 0xFFFFU;
  size_t i;
  int bit;

  for (i = 0; i < len; i++) {
    crc ^= (uint16_t)bytes[i] << 8;
    for (bit = 0; bit < 8; bit++) {
      if (crc & 0x8000U)
        crc = (uint16_t)((crc << 1) ^ 0x1021U);
      else
        crc <<= 1;
    }
  }

  return crc;
}

/**
 * build_entry() - Preenche os campos de texto de uma struct vault_entry.
 * @entry: Estrutura de destino.
 * @label: Servico ou identificador (deve caber em VAULT_ENTRY_LABEL_SIZE).
 * @username: Usuario ou e-mail (deve caber em VAULT_ENTRY_USERNAME_SIZE).
 * @password: Senha (deve caber em VAULT_ENTRY_PASSWORD_SIZE).
 *
 * Context: Qualquer contexto.
 * Return: Sempre 0.
 */
static inline int build_entry(struct vault_entry *entry, char *label, char *username,
                              char *password) {
  strcpy(entry->label, label);
  strcpy(entry->username, username);
  strcpy(entry->password, password);
  return 0;
}

/**
 * transform_entry_to_payload() - Copia uma credencial para o buffer de payload.
 * @payload: Buffer de destino (sizeof(struct vault_entry) bytes).
 * @entry: Credencial de origem (se NULL, nao realiza copia).
 *
 * Context: Qualquer contexto.
 * Return: Sempre 0.
 */
static inline int transform_entry_to_payload(uint8_t *payload, const struct vault_entry *entry) {
  if (payload && entry)
    memcpy(payload, entry, sizeof(struct vault_entry));
  return 0;
}

/**
 * transform_payload_to_entry() - Copia o buffer de payload para uma credencial.
 * @entry: Credencial de destino (se NULL, nao realiza copia).
 * @payload: Buffer de origem (sizeof(struct vault_entry) bytes).
 *
 * Context: Qualquer contexto.
 * Return: Sempre 0.
 */
static inline int transform_payload_to_entry(struct vault_entry *entry, const uint8_t *payload) {
  if (entry && payload)
    memcpy(entry, payload, sizeof(struct vault_entry));
  return 0;
}

/**
 * clear_packet() - Zera todos os bytes de uma struct vault_packet.
 * @packet: Pacote a ser limpo (ignorado se NULL).
 *
 * Context: Qualquer contexto.
 * Return: Sempre 0.
 */
static inline int clear_packet(struct vault_packet *packet) {
  if (packet)
    memset(packet, 0, sizeof(*packet));
  return 0;
}

/**
 * build_packet() - Valida parametros, monta um vault_packet e calcula o CRC-16.
 * @packet: Pacote de destino a ser preenchido.
 * @cmd: Comando do protocolo (enum VAULT_COMMAND).
 * @status: Status inicial (enum VAULT_STATUS).
 * @slot: Indice do slot (0..VAULT_SLOTS - 1).
 * @entry: Credencial opcional para copiar no payload (pode ser NULL).
 *
 * Context: Qualquer contexto.
 * Return: 0 em sucesso, VAULT_ERR_INVALID ou VAULT_ERR_SLOT se invalido.
 */
static inline int build_packet(struct vault_packet *packet, enum VAULT_COMMAND cmd,
                               enum VAULT_STATUS status, uint8_t slot, struct vault_entry *entry) {
  if (!packet)
    return VAULT_ERR_INVALID;

  clear_packet(packet);
  packet->magic = VAULT_MAGIC;

  if (cmd > VAULT_CMD_STATUS) {
    clear_packet(packet);
    return VAULT_ERR_INVALID;
  }
  packet->cmd = cmd;

  if (status > VAULT_ERR_INVALID) {
    clear_packet(packet);
    return VAULT_ERR_INVALID;
  }
  packet->status = status;

  if (slot >= VAULT_SLOTS) {
    clear_packet(packet);
    return VAULT_ERR_SLOT;
  }
  packet->slot = slot;

  transform_entry_to_payload(packet->payload, entry);
  packet->checksum = vault_calc_checksum(packet);
  return 0;
}

#endif
