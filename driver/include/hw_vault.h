/* SPDX-License-Identifier: GPL-2.0 */
#ifndef HW_VAULT_H
#define HW_VAULT_H

#include "../common/vault_protocol.h"
#include <linux/atomic.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/mutex.h>

/**
 * struct hw_vault_stats - Estatisticas de uso do driver expostas em /proc/hw_vault.
 * @opens: Quantidade de chamadas open() bem-sucedidas.
 * @open_errors: Quantidade de chamadas open() que falharam.
 * @reads: Total de chamadas read() processadas.
 * @writes: Total de chamadas write() processadas.
 * @ioctls: Total de chamadas unlocked_ioctl() processadas.
 * @op_errors: Total de operacoes que retornaram erro (exclui EAGAIN e sinais).
 * @timeouts: Total de timeouts ocorridos durante recepcao na serial.
 * @tx_bytes: Total de bytes transmitidos para a ESP32.
 * @rx_bytes: Total de bytes recebidos da ESP32.
 * @last_op: Instante da ultima operacao em segundos desde epoch (0 = nenhuma).
 *
 * Os campos usam atomic64_t porque podem ser atualizados fora do mutex do
 * monitor nos caminhos de retorno de open(), read(), write() e ioctl().
 */
struct hw_vault_stats {
  atomic64_t opens, open_errors;
  atomic64_t reads, writes, ioctls;
  atomic64_t op_errors;
  atomic64_t timeouts;
  atomic64_t tx_bytes, rx_bytes;
  atomic64_t last_op;
};

/**
 * struct hw_vault_dev - Estado global do dispositivo de caractere /dev/hw_vault.
 * @baudrate: Taxa de transmissao configurada na UART (BAUDRATE).
 * @port: Caminho da porta serial USB da ESP32 (ex.: /dev/ttyUSB0).
 * @serial_file: Descritor de arquivo do kernel aberto para a porta serial.
 * @dev: Ponteiro para o device criado em /dev/hw_vault.
 * @class: Ponteiro para a classe sysfs hw_vault.
 * @cdev: Estrutura do character device registrada no kernel.
 * @num: Par major/minor alocado para o modulo.
 * @tx_packets: Pacotes completos enviados (protegido pelo monitor_lock).
 * @tx_errors: Falhas de envio de pacote (protegido pelo monitor_lock).
 * @rx_packets: Pacotes validos recebidos (protegido pelo monitor_lock).
 * @rx_errors: Falhas de recepcao ou checksum (protegido pelo monitor_lock).
 * @timeout_ms: Timeout de recepcao em milissegundos no modo bloqueante.
 * @rx_buf: Buffer de montagem do pacote serial atual.
 * @rx_idx: Quantidade de bytes ja acumulados em @rx_buf.
 * @rx_ready: Tamanho disponivel para leitura apos pacote completo em @rx_buf.
 * @rx_offset: Deslocamento de consumo parcial de @rx_buf por read().
 * @secret: Segredo compartilhado usado no HMAC-SHA256 do handshake.
 * @authenticated: Indica se a sessao atual esta autenticada (1) ou nao (0).
 * @active_slot: Indice do slot ativo usado por VAULT_IOC_WRITE_ENTRY (0..15).
 * @occupied_mask: Bitmask da ultima ocupacao conhecida dos slots na ESP32.
 * @occupied_known: Indica se @occupied_mask ja foi consultada (1) ou nao (0).
 * @stats: Contadores atomicos de utilizacao do driver.
 */
struct hw_vault_dev {
  unsigned int baudrate;
  char *port;
  struct file *serial_file;
  struct device *dev;
  struct class *class;
  struct cdev cdev;
  dev_t num;

  /* Contadores de pacotes (protegidos por monitor_lock) */
  unsigned long tx_packets, tx_errors, rx_packets, rx_errors;

  /* Estado de montagem e leitura parcial da serial */
  unsigned int timeout_ms;
  uint8_t rx_buf[sizeof(struct vault_packet)];
  size_t rx_idx;
  size_t rx_ready;
  size_t rx_offset;

  /* Estado da sessao e segredo do handshake */
  char *secret;
  uint8_t authenticated;
  uint8_t active_slot;

  /* Ultima ocupacao conhecida dos slots (atualizada pelos ioctls) */
  uint16_t occupied_mask;
  uint8_t occupied_known;

  struct hw_vault_stats stats;
};

/* Instancia global unica do dispositivo gerenciada pelo modulo. */
extern struct hw_vault_dev hw_vault;
#endif
