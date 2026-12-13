/* SPDX-License-Identifier: GPL-2.0 */
#ifndef VAULT_IOCTL
#define VAULT_IOCTL

#ifdef __KERNEL__
#include <linux/ioctl.h>
#include <linux/types.h>
#else
#include <stdint.h>
#include <sys/ioctl.h>
#endif

#include "vault_protocol.h"

/* Numero magico exclusivo do driver hw_vault para comandos ioctl. */
#define VAULT_IOC_MAGIC 0xE0

/* Comandos ioctl expostos em /dev/hw_vault. */
#define VAULT_IOC_HANDSHAKE _IO(VAULT_IOC_MAGIC, 1)
#define VAULT_IOC_SET_SLOT _IOW(VAULT_IOC_MAGIC, 2, uint8_t)
#define VAULT_IOC_WRITE_ENTRY _IOW(VAULT_IOC_MAGIC, 3, struct vault_entry)
#define VAULT_IOC_READ_ENTRY _IOWR(VAULT_IOC_MAGIC, 4, struct vault_read_req)
#define VAULT_IOC_DELETE_SLOT _IOW(VAULT_IOC_MAGIC, 5, uint8_t)
#define VAULT_IOC_CLEAR _IO(VAULT_IOC_MAGIC, 6)
#define VAULT_IOC_STATUS _IOR(VAULT_IOC_MAGIC, 7, struct vault_status)
#define VAULT_IOC_MAXNR 7

/**
 * struct vault_status - Estado do dispositivo retornado por VAULT_IOC_STATUS.
 * @connected: 1 se a porta serial esta aberta e respondendo; 0 caso contrario.
 * @authenticated: 1 se o handshake da sessao atual foi concluido; 0 caso contrario.
 * @active_slot: Indice do slot ativo usado por VAULT_IOC_WRITE_ENTRY (0..15).
 * @reserved: Byte explicito de alinhamento (evita vazamento de padding).
 * @occupied_mask: Bitmask indicando os slots ocupados na ESP32 (bit i = slot i).
 */
struct vault_status {
  uint8_t connected;
  uint8_t authenticated;
  uint8_t active_slot;
  uint8_t reserved;
  uint16_t occupied_mask;
};

/**
 * struct vault_read_req - Requisicao/resposta de VAULT_IOC_READ_ENTRY.
 * @slot: Indice do slot a ser lido (entrada, 0..VAULT_SLOTS - 1).
 * @entry: Credencial preenchida pelo driver em caso de sucesso (saida).
 */
struct vault_read_req {
  uint8_t slot;
  struct vault_entry entry;
};

#endif
