#ifndef VAULT_PROTOCOL_H
#define VAULT_PROTOCOL_H

#ifdef __KERNEL__
// Bibliotecas exclusivas do kernel
#include <linux/stddef.h>
#include <linux/string.h>
#include <linux/types.h>
#else
// Bibliotecas exclusivas da ESP
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#endif

#define BAUDRATE 115200

#define VAULT_ENTRY_LABEL_SIZE 40
#define VAULT_ENTRY_USERNAME_SIZE 40
#define VAULT_ENTRY_PASSWORD_SIZE 256

#define VAULT_SLOTS 16
#define VAULT_MAGIC 0x564C5431U // "VLT1" em ASCII
#define VAULT_RX_TIMEOUT 500    // 500 ms

struct __attribute__((packed)) vault_entry {
  char label[VAULT_ENTRY_LABEL_SIZE];
  char username[VAULT_ENTRY_USERNAME_SIZE];
  char password[VAULT_ENTRY_PASSWORD_SIZE];
};

struct __attribute__((packed)) vault_packet {
  uint32_t magic;
  uint8_t cmd;
  uint8_t status;
  uint8_t slot;
  uint8_t reserved;
  uint8_t payload[sizeof(struct vault_entry)];
  uint16_t checksum;
};

enum VAULT_COMMAND {
  VAULT_CMD_HANDSHAKE = 0x00,
  VAULT_CMD_SET_SLOT = 0x01,
  VAULT_CMD_WRITE = 0x02,
  VAULT_CMD_READ = 0x03,
  VAULT_CMD_DELETE = 0x04,
  VAULT_CMD_CLEAR = 0x05,
  VAULT_CMD_STATUS = 0x06
};

enum VAULT_STATUS {
  VAULT_OK = 0x00,
  VAULT_ERR_AUTH = 0x01,
  VAULT_ERR_SLOT = 0x02,
  VAULT_ERR_EMPTY = 0x03,
  VAULT_ERR_FULL = 0x04,
  VAULT_ERR_CHECKSUM = 0x05,
  VAULT_ERR_INVALID = 0x06
};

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

static inline int build_entry(struct vault_entry *entry, char *label, char *username,
                              char *password) {
  strcpy(entry->label, label);
  strcpy(entry->username, username);
  strcpy(entry->password, password);
  return 0;
}

static inline int transform_entry_to_payload(uint8_t *payload, const struct vault_entry *entry) {
  if (payload && entry)
    memcpy(payload, entry, sizeof(struct vault_entry));
  return 0;
}

static inline int transform_payload_to_entry(struct vault_entry *entry, const uint8_t *payload) {
  if (entry && payload)
    memcpy(entry, payload, sizeof(struct vault_entry));
  return 0;
}

static inline int clear_packet(struct vault_packet *packet) {
  if (packet)
    memset(packet, 0, sizeof(*packet));
  return 0;
}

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
