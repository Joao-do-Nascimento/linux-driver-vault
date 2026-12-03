#ifndef VAULT_PROTOCOL_H
#define VAULT_PROTOCOL_H

#ifdef __KERNEL__
#include <linux/ioctl.h>
#include <linux/types.h>
#else
#include <stdint.h>
#include <sys/ioctl.h>
#endif

/* Assinatura do protocolo ("VLT1" em ASCII) */
#define VAULT_MAGIC 0x564C5431U

/* Capacidade e tamanhos dos campos (VAULT_PASS_LEN e multiplo de 16 para AES-256) */
#define VAULT_MAX_SLOTS 16
#define VAULT_SERVICE_LEN 32
#define VAULT_USER_LEN 32
#define VAULT_PASS_LEN 64

/* Comandos do protocolo serial (Driver <-> ESP32) */
enum vault_cmd {
  CMD_HELLO = 0x01,      /* Handshake de identificacao do firmware */
  CMD_WRITE = 0x02,      /* Grava credencial em um slot na NVS */
  CMD_READ = 0x03,       /* Le credencial de um slot da NVS */
  CMD_DELETE = 0x04,     /* Apaga um slot especifico */
  CMD_CLEAR = 0x05,      /* Apaga todos os slots do cofre */
  CMD_LIST_SLOTS = 0x06, /* Retorna bitmask (16 bits) dos slots ocupados */
};

/* Codigos de status retornados pela ESP32 */
enum vault_status {
  STATUS_OK = 0x00,
  STATUS_ERR_MAGIC = 0x01,
  STATUS_ERR_CHECKSUM = 0x02,
  STATUS_ERR_SLOT = 0x03,
  STATUS_ERR_EMPTY = 0x04,
  STATUS_ERR_CRYPTO = 0x05,
  STATUS_ERR_NVS = 0x06,
  STATUS_ERR_CMD = 0x07,
};

/*
 * Credencial em texto claro trafegada entre User-Space <-> Driver <-> ESP32.
 * Tamanho fixo: 32 + 32 + 64 = 128 bytes.
 */
struct __attribute__((packed)) vault_entry {
  char service[VAULT_SERVICE_LEN];
  char username[VAULT_USER_LEN];
  char password[VAULT_PASS_LEN];
};

/*
 * Frame binario trafegado pela UART (115200 baud, 8N1).
 * Tamanho fixo: 4 + 1 + 1 + 1 + 1 + 2 + 2 + 128 = 140 bytes.
 */
struct __attribute__((packed)) vault_packet {
  uint32_t magic;             /* Sempre VAULT_MAGIC */
  uint8_t cmd;                /* enum vault_cmd */
  uint8_t slot;               /* Indice do slot (0 a VAULT_MAX_SLOTS - 1) */
  uint8_t status;             /* enum vault_status */
  uint8_t reserved;           /* Alinhamento / expansao futura */
  uint16_t occupied_mask;     /* Bitmask de slots ocupados (usado no CMD_LIST_SLOTS) */
  uint16_t checksum;          /* Checksum simples sobre cabecalho + payload */
  struct vault_entry payload; /* Dados da credencial */
};

/* Estrutura de status exposta ao User-Space via ioctl */
struct vault_device_status {
  uint8_t connected;      /* 1 se handshake respondeu OK, 0 caso contrario */
  uint8_t active_slot;    /* Slot selecionado atualmente para read()/write() */
  uint16_t occupied_mask; /* Bitmask dos slots ocupados na ESP32 */
  uint32_t tx_packets;    /* Total de pacotes enviados pelo driver */
  uint32_t rx_packets;    /* Total de respostas validas recebidas */
};

/* Comandos ioctl do char device (/dev/hw_vault) */
#define VAULT_IOC_MAGIC 'V'

#define VAULT_IOC_CONNECT _IO(VAULT_IOC_MAGIC, 1)
#define VAULT_IOC_SET_SLOT _IOW(VAULT_IOC_MAGIC, 2, uint8_t)
#define VAULT_IOC_DELETE_SLOT _IOW(VAULT_IOC_MAGIC, 3, uint8_t)
#define VAULT_IOC_CLEAR_ALL _IO(VAULT_IOC_MAGIC, 4)
#define VAULT_IOC_GET_STATUS _IOR(VAULT_IOC_MAGIC, 5, struct vault_device_status)

/*
 * Calculo inline de checksum (soma de 16 bits sobre todo o pacote,
 * zerando o proprio campo checksum durante o calculo).
 */
static inline uint16_t vault_calc_checksum(const struct vault_packet *pkt) {
  const uint8_t *bytes = (const uint8_t *)pkt;
  uint32_t sum = 0;
  size_t i;

  for (i = 0; i < sizeof(struct vault_packet); i++) {
    /* Pula os 2 bytes do campo checksum (offset 10 e 11) */
    if (i == 10 || i == 11)
      continue;
    sum += bytes[i];
  }

  return (uint16_t)(sum & 0xFFFFU);
}

#endif /* VAULT_PROTOCOL_H */
