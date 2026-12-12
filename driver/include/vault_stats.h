#ifndef HW_VAULT_STATS_H
#define HW_VAULT_STATS_H

#include <linux/atomic.h>
#include <linux/errno.h>
#include <linux/timekeeping.h>

#include "hw_vault.h"

/*
 * Conta uma operacao (open, read, write ou ioctl) e o erro dela, se houver.
 * EAGAIN e sinal nao contam como erro: sao o comportamento esperado de
 * O_NONBLOCK e do Ctrl+C.
 */
static inline void vault_stats_op(atomic64_t *counter, long ret) {
  atomic64_inc(counter);
  atomic64_set(&hw_vault.stats.last_op, ktime_get_real_seconds());
  if (ret < 0 && ret != -EAGAIN && ret != -ERESTARTSYS && ret != -EINTR)
    atomic64_inc(&hw_vault.stats.op_errors);
}

void vault_stats_reset(void);

#endif
