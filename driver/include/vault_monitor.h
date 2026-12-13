/* SPDX-License-Identifier: GPL-2.0 */
#ifndef VAULT_MONITOR_H
#define VAULT_MONITOR_H

#include "../common/vault_protocol.h"
#include <linux/types.h>

/* Inicializacao e destruicao do mutex interno do monitor. */
void vault_monitor_init(void);
void vault_monitor_destroy(void);

/* Controle de abertura exclusiva e estado de uso da porta serial. */
int vault_monitor_acquire(void);
bool vault_monitor_in_use(void);

/* Travamento externo do monitor para leitura/escrita consistente (ex.: /proc). */
int vault_monitor_lock(void);
void vault_monitor_unlock(void);
void vault_monitor_release(void);

/* Operacoes serializadas de envio, recepcao parcial e transacao de pacotes. */
int vault_monitor_send(const struct vault_packet *pkt);
ssize_t vault_monitor_recv_bytes(uint8_t *kbuf, size_t max_len, bool nonblock);

int vault_monitor_transact(struct vault_packet *req, struct vault_packet *res);
int vault_monitor_authenticate(void);

#endif
