#ifndef HW_VAULT_H
#define HW_VAULT_H

#include "../common/vault_protocol.h"
#include <linux/atomic.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/mutex.h>

/*
 * Estatisticas de uso (issue #7), mostradas em /proc/hw_vault. Sao atomicas
 * porque open, read, write e ioctl atualizam fora do mutex do monitor.
 */
struct hw_vault_stats {
  atomic64_t opens, open_errors; // open com sucesso e com falha
  atomic64_t reads, writes, ioctls;
  atomic64_t op_errors;          // operacoes que devolveram erro
  atomic64_t timeouts;           // a ESP nao respondeu a tempo
  atomic64_t tx_bytes, rx_bytes; // bytes na serial, em cada sentido
  atomic64_t last_op;            // horario da ultima operacao (segundos, 0 = nenhuma)
};

struct hw_vault_dev {
  unsigned int baudrate;
  char *port;
  struct file *serial_file;
  struct device *dev;
  struct class *class;
  struct cdev cdev;
  dev_t num;

  // Contadores
  unsigned long tx_packets, tx_errors, rx_packets, rx_errors;

  // Leitura
  unsigned int timeout_ms;
  uint8_t rx_buf[sizeof(struct vault_packet)];
  size_t rx_idx;
  size_t rx_ready;
  size_t rx_offset;

  // Sessão
  char *secret;
  uint8_t authenticated;
  uint8_t active_slot;

  // Ultima ocupacao conhecida dos slots (atualizada pelos ioctls)
  uint16_t occupied_mask;
  uint8_t occupied_known;

  struct hw_vault_stats stats;
};

extern struct hw_vault_dev hw_vault;
#endif
