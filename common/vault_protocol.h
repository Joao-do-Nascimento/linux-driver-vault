#ifndef VAULT_PROTOCOL_H
#define VAULT_PROTOCOL_H

#ifdef __KERNEL__
// Bibliotecas exclusivas do kernel
#include <linux/stddef.h>
#include <linux/types.h>
#else
// Bibliotecas exclusivas da ESP
#include <stddef.h>
#include <stdint.h>
#endif

#define BAUDRATE 9600

#define VAULT_ENTRY_LABEL_SIZE 40
#define VAULT_ENTRY_USERNAME_SIZE 40
#define VAULT_ENTRY_PASSWORD_SIZE 256

#define VAULT_SLOTS 16
#define VAULT_MAGIC 0x564C5431U // "VLT1" em ASCII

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
  uint16_t payload_len;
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

#endif
