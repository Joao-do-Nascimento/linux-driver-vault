/* SPDX-License-Identifier: GPL-2.0 */
#ifndef HW_VAULT_MONITOR_HELPERS
#define HW_VAULT_MONITOR_HELPERS

#include <linux/fs.h>
#include <linux/types.h>

#include "../common/vault_protocol.h"

/*
 * Funcoes auxiliares de baixo nivel para configuracao da UART, limpeza de
 * buffers e envio/recepcao de frames. Devem ser chamadas com monitor_lock
 * travado pelo monitor.
 */
int configure_serial(struct file *filp, unsigned int baudrate);
void reset_rx_state(void);
void drain_serial_rx(struct file *filp);
int vault_send_packet(const struct vault_packet *packet);
int vault_recv_packet(bool nonblock);
int logout(void);
int transact_locked(const struct vault_packet *req, struct vault_packet *res);

#endif
