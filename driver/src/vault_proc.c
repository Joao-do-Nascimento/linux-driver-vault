/* SPDX-License-Identifier: GPL-2.0 */
/**
 * vault_proc.c - Interface /proc/hw_vault para estado, estatisticas e ajustes.
 *
 * Comandos aceitos na escrita (exige root, permissao 0644):
 * - reset: zera as estatisticas
 * - timeout_ms=<1..60000>: ajusta o timeout de leitura da serial
 * - slot=<0..15>: ajusta o slot ativo
 *
 * Valores invalidos retornam -EINVAL sem alterar o estado do driver.
 */
#include <linux/kernel.h>
#include <linux/namei.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/string.h>
#include <linux/timekeeping.h>
#include <linux/uaccess.h>

#include "../common/vault_protocol.h"
#include "../include/hw_vault.h"
#include "../include/vault_monitor.h"
#include "../include/vault_proc.h"
#include "../include/vault_stats.h"

#define VAULT_PROC_NAME "hw_vault"
#define VAULT_PROC_MAX_TIMEOUT_MS 60000U
#define VAULT_PROC_CMD_MAX 32

static struct proc_dir_entry *proc_entry;

/**
 * vault_stats_reset() - Zera todos os contadores de estatisticas do driver.
 *
 * Context: Contexto de processo. Deve ser chamada com @monitor_lock travado
 *          para consistencia com @tx_packets, @rx_packets, @tx_errors e @rx_errors.
 */
void vault_stats_reset(void) {
  struct hw_vault_stats *s = &hw_vault.stats;

  atomic64_set(&s->opens, 0);
  atomic64_set(&s->open_errors, 0);
  atomic64_set(&s->reads, 0);
  atomic64_set(&s->writes, 0);
  atomic64_set(&s->ioctls, 0);
  atomic64_set(&s->op_errors, 0);
  atomic64_set(&s->timeouts, 0);
  atomic64_set(&s->tx_bytes, 0);
  atomic64_set(&s->rx_bytes, 0);
  atomic64_set(&s->last_op, 0);
  hw_vault.tx_packets = hw_vault.tx_errors = 0;
  hw_vault.rx_packets = hw_vault.rx_errors = 0;
}

/**
 * port_present() - Verifica se o caminho da porta serial existe no VFS.
 * @path: Caminho da porta (ex.: /dev/ttyUSB0).
 *
 * Context: Contexto de processo (pode dormir).
 * Return: true se o caminho existir; false caso contrario.
 */
static bool port_present(const char *path) {
  struct path p;

  if (kern_path(path, LOOKUP_FOLLOW, &p) != 0)
    return false;
  path_put(&p);
  return true;
}

/**
 * show_slots() - Imprime a lista de slots ocupados no buffer seq_file.
 * @m: Contexto seq_file de saida.
 * @known: Indica se a ocupacao ja foi consultada junto a ESP32.
 * @mask: Bitmask de ocupacao dos slots (bit i = slot i ocupado).
 *
 * Context: Contexto de processo.
 */
static void show_slots(struct seq_file *m, uint8_t known, uint16_t mask) {
  int i, n = 0;

  seq_puts(m, "slots ocupados    : ");
  if (!known) {
    seq_puts(m, "desconhecido (rode vault_cli status)\n");
    return;
  }
  for (i = 0; i < VAULT_SLOTS; i++) {
    if (mask & (1U << i)) {
      seq_printf(m, "%d ", i);
      n++;
    }
  }
  seq_printf(m, "%s(%d de %d)\n", n ? "" : "nenhum ", n, VAULT_SLOTS);
}

/**
 * vault_proc_show() - Renderiza o conteudo de /proc/hw_vault via seq_file.
 * @m: Contexto seq_file de saida.
 * @v: Ponteiro de iteracao (nao utilizado em single_open).
 *
 * Copia o estado protegido sob vault_monitor_lock() para evitar leituras
 * inconsistentes no meio de uma transacao.
 *
 * Context: Contexto de processo (pode dormir).
 * Return: 0 em sucesso ou -ERESTARTSYS se interrompido ao aguardar o lock.
 */
static int vault_proc_show(struct seq_file *m, void *v) {
  struct hw_vault_stats *s = &hw_vault.stats;
  unsigned long tx_packets, rx_packets, tx_errors, rx_errors;
  unsigned int timeout;
  uint8_t authenticated, active_slot, known;
  uint16_t mask;
  time64_t last;
  bool present = port_present(hw_vault.port);
  int ret;

  /* Copia o estado com o monitor travado, para nao pegar no meio de um comando. */
  ret = vault_monitor_lock();
  if (ret)
    return ret;
  timeout = hw_vault.timeout_ms;
  authenticated = hw_vault.authenticated;
  active_slot = hw_vault.active_slot;
  known = hw_vault.occupied_known;
  mask = hw_vault.occupied_mask;
  tx_packets = hw_vault.tx_packets;
  rx_packets = hw_vault.rx_packets;
  tx_errors = hw_vault.tx_errors;
  rx_errors = hw_vault.rx_errors;
  vault_monitor_unlock();

  seq_puts(m, "== estado\n");
  seq_printf(m, "porta             : %s (%s)\n", hw_vault.port,
             present ? "ESP conectada" : "ESP ausente");
  seq_printf(m, "baud              : %u\n", hw_vault.baudrate);
  seq_printf(m, "timeout_ms        : %u\n", timeout);
  seq_printf(m, "em uso            : %s\n", vault_monitor_in_use() ? "sim" : "nao");
  seq_printf(m, "autenticado       : %s\n", authenticated ? "sim" : "nao");
  seq_printf(m, "slot ativo        : %u\n", active_slot);
  show_slots(m, known, mask);

  seq_puts(m, "\n== estatisticas\n");
  seq_printf(m, "open              : %lld (falhas: %lld)\n", atomic64_read(&s->opens),
             atomic64_read(&s->open_errors));
  seq_printf(m, "read              : %lld\n", atomic64_read(&s->reads));
  seq_printf(m, "write             : %lld\n", atomic64_read(&s->writes));
  seq_printf(m, "ioctl             : %lld\n", atomic64_read(&s->ioctls));
  seq_printf(m, "erros             : %lld\n", atomic64_read(&s->op_errors));
  seq_printf(m, "timeouts          : %lld\n", atomic64_read(&s->timeouts));
  seq_printf(m, "bytes enviados    : %lld\n", atomic64_read(&s->tx_bytes));
  seq_printf(m, "bytes recebidos   : %lld\n", atomic64_read(&s->rx_bytes));
  seq_printf(m, "pacotes enviados  : %lu (falhas: %lu)\n", tx_packets, tx_errors);
  seq_printf(m, "pacotes recebidos : %lu (falhas: %lu)\n", rx_packets, rx_errors);
  last = atomic64_read(&s->last_op);
  if (last)
    seq_printf(m, "ultima operacao   : ha %lld s\n", ktime_get_real_seconds() - last);
  else
    seq_puts(m, "ultima operacao   : nenhuma\n");

  seq_puts(m, "\n== comandos (echo <comando> > /proc/hw_vault, como root)\n");
  seq_puts(m, "reset             : zera as estatisticas\n");
  seq_printf(m, "timeout_ms=<n>    : muda o timeout de leitura (1 a %u)\n",
             VAULT_PROC_MAX_TIMEOUT_MS);
  seq_printf(m, "slot=<n>          : muda o slot ativo (0 a %d)\n", VAULT_SLOTS - 1);
  return 0;
}

/**
 * vault_proc_open() - Abre /proc/hw_vault usando a interface single_open().
 * @inode: Inode do arquivo em /proc.
 * @file: Descritor aberto pelo processo.
 *
 * Context: Contexto de processo (pode dormir).
 * Return: 0 em sucesso ou erro negativo de single_open().
 */
static int vault_proc_open(struct inode *inode, struct file *file) {
  return single_open(file, vault_proc_show, NULL);
}

/**
 * vault_proc_write() - Processa comandos de configuracao escritos em /proc/hw_vault.
 * @file: Descritor aberto em /proc/hw_vault.
 * @ubuf: Buffer de texto em espaco de usuario.
 * @len: Tamanho da escrita em bytes.
 * @off: Deslocamento do arquivo (nao utilizado).
 *
 * Copia no maximo VAULT_PROC_CMD_MAX - 1 bytes, remove espacos/quebra de linha
 * com strim() e aplica o comando sob vault_monitor_lock().
 *
 * Context: Contexto de processo (pode dormir).
 * Return: @len em sucesso ou errno negativo (-EINVAL, -EFAULT, -ERESTARTSYS).
 */
static ssize_t vault_proc_write(struct file *file, const char __user *ubuf, size_t len,
                                loff_t *off) {
  char buf[VAULT_PROC_CMD_MAX];
  char *cmd;
  unsigned int value;
  int ret;

  if (len == 0 || len >= sizeof(buf))
    return -EINVAL;
  if (copy_from_user(buf, ubuf, len))
    return -EFAULT;
  buf[len] = '\0';
  cmd = strim(buf);

  if (strcmp(cmd, "reset") == 0) {
    ret = vault_monitor_lock();
    if (ret)
      return ret;
    vault_stats_reset();
    vault_monitor_unlock();
    pr_info("[HW VAULT]: estatisticas zeradas\n");
    return len;
  }

  if (strncmp(cmd, "timeout_ms=", 11) == 0) {
    if (kstrtouint(cmd + 11, 10, &value) || value == 0 || value > VAULT_PROC_MAX_TIMEOUT_MS)
      return -EINVAL;
    ret = vault_monitor_lock();
    if (ret)
      return ret;
    hw_vault.timeout_ms = value;
    vault_monitor_unlock();
    pr_info("[HW VAULT]: timeout_ms=%u\n", value);
    return len;
  }

  if (strncmp(cmd, "slot=", 5) == 0) {
    if (kstrtouint(cmd + 5, 10, &value) || value >= VAULT_SLOTS)
      return -EINVAL;
    ret = vault_monitor_lock();
    if (ret)
      return ret;
    hw_vault.active_slot = (uint8_t)value;
    vault_monitor_unlock();
    pr_info("[HW VAULT]: slot ativo=%u\n", value);
    return len;
  }

  return -EINVAL;
}

static const struct proc_ops vault_proc_ops = {
    .proc_open = vault_proc_open,
    .proc_read = seq_read,
    .proc_lseek = seq_lseek,
    .proc_release = single_release,
    .proc_write = vault_proc_write,
};

/**
 * vault_proc_init() - Cria a entrada /proc/hw_vault com permissao 0644.
 *
 * Context: Contexto de processo durante module_init().
 * Return: 0 em sucesso ou -ENOMEM em caso de falha na criacao.
 */
int vault_proc_init(void) {
  proc_entry = proc_create(VAULT_PROC_NAME, 0644, NULL, &vault_proc_ops);
  return proc_entry ? 0 : -ENOMEM;
}

/**
 * vault_proc_exit() - Remove a entrada /proc/hw_vault se estiver criada.
 *
 * Context: Contexto de processo durante module_exit() ou rollback do init.
 */
void vault_proc_exit(void) {
  if (proc_entry) {
    proc_remove(proc_entry);
    proc_entry = NULL;
  }
}
