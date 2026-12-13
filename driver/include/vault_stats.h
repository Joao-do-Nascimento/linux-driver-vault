/* SPDX-License-Identifier: GPL-2.0 */
#ifndef HW_VAULT_STATS_H
#define HW_VAULT_STATS_H

#include <linux/atomic.h>
#include <linux/errno.h>
#include <linux/timekeeping.h>

#include "hw_vault.h"

/**
 * vault_stats_op() - Contabiliza uma operacao do driver e eventual erro.
 * @counter: Ponteiro para o contador atomico da operacao executada.
 * @ret: Codigo de retorno da operacao (negativo indica erro).
 *
 * Atualiza @counter e o timestamp da ultima operacao em @hw_vault.stats.
 * Retornos -EAGAIN, -ERESTARTSYS e -EINTR nao incrementam @op_errors por
 * representarem comportamento esperado de O_NONBLOCK e interrupcao por sinal.
 *
 * Context: Qualquer contexto.
 */
static inline void vault_stats_op(atomic64_t *counter, long ret) {
  atomic64_inc(counter);
  atomic64_set(&hw_vault.stats.last_op, ktime_get_real_seconds());
  if (ret < 0 && ret != -EAGAIN && ret != -ERESTARTSYS && ret != -EINTR)
    atomic64_inc(&hw_vault.stats.op_errors);
}

/* Zera os contadores de estatisticas (deve ser chamado com monitor_lock). */
void vault_stats_reset(void);

#endif
