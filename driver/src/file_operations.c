/* SPDX-License-Identifier: GPL-2.0 */
#define FILE_OPERATIONS

#include <linux/fs.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "../common/vault_protocol.h"
#include "../include/file_operations.h"
#include "../include/hw_vault.h"
#include "../include/ioctl_operations.h"
#include "../include/vault_monitor.h"
#include "../include/vault_stats.h"

/**
 * device_open() - Abre /dev/hw_vault de forma exclusiva e configura a serial.
 * @inode: Inode do character device.
 * @file: Estrutura do arquivo aberto pelo processo.
 *
 * Adquire acesso exclusivo via vault_monitor_acquire() e contabiliza sucesso
 * ou falha nas estatisticas. Retorna mensagem especifica para -EACCES quando
 * o processo nao possui permissao na porta serial (grupo dialout).
 *
 * Context: Contexto de processo (pode dormir).
 * Return: 0 em sucesso, -EBUSY se ja estiver aberto ou outro errno negativo.
 */
int device_open(struct inode *inode, struct file *file) {
  int ret = vault_monitor_acquire();
  if (ret < 0) {
    vault_stats_op(&hw_vault.stats.open_errors, ret);
    if (ret == -EACCES)
      pr_err("[HW VAULT]: permissao negada ao abrir %s (-EACCES): "
             "verifique se o usuario esta no grupo dialout\n",
             hw_vault.port);
    else
      pr_err("[HW VAULT]: falha ao abrir %s (%d)\n", hw_vault.port, ret);
    return ret;
  }
  vault_stats_op(&hw_vault.stats.opens, 0);
  pr_info("[HW VAULT]: %s aberto\n", hw_vault.port);
  return 0;
}

/**
 * device_release() - Fecha /dev/hw_vault e encerra a sessao com a ESP32.
 * @inode: Inode do character device.
 * @file: Estrutura do arquivo sendo fechado.
 *
 * Context: Contexto de processo (pode dormir).
 * Return: Sempre 0.
 */
int device_release(struct inode *inode, struct file *file) {
  vault_monitor_release();
  return 0;
}

/**
 * do_read() - Executa a leitura de bytes de /dev/hw_vault para o user-space.
 * @filp: Estrutura do arquivo aberto (usada para checar O_NONBLOCK).
 * @buffer: Buffer de destino em espaco de usuario.
 * @length: Quantidade maxima de bytes solicitados.
 *
 * O dispositivo opera como fluxo de pacotes e o offset e ignorado de
 * proposito. O buffer temporario do kernel e limpo com memzero_explicit()
 * antes do retorno para evitar vazamento de credenciais em memoria.
 *
 * Context: Contexto de processo (pode dormir, exceto se O_NONBLOCK sem dados).
 * Return: Numero de bytes copiados, 0 se @length for 0 ou errno negativo.
 */
static ssize_t do_read(struct file *filp, char __user *buffer, size_t length) {
  if (length == 0)
    return 0;

  uint8_t kbuff[sizeof(struct vault_packet)];
  size_t to_read = sizeof(kbuff) < length ? sizeof(kbuff) : length;
  ssize_t n = vault_monitor_recv_bytes(kbuff, to_read, (filp->f_flags & O_NONBLOCK) != 0);
  if (n <= 0)
    return n;

  int bad = (copy_to_user(buffer, kbuff, (size_t)n) != 0);
  memzero_explicit(kbuff, sizeof(kbuff));

  return bad ? -EFAULT : n;
}

/**
 * device_read() - Callback read() de /dev/hw_vault com contabilizacao.
 * @filp: Estrutura do arquivo aberto.
 * @buffer: Buffer de destino em espaco de usuario.
 * @length: Quantidade maxima de bytes solicitados.
 * @offset: Ignorado (dispositivo de fluxo).
 *
 * Context: Contexto de processo (pode dormir).
 * Return: Quantidade de bytes lidos ou errno negativo.
 */
ssize_t device_read(struct file *filp, char __user *buffer, size_t length, loff_t *offset) {
  ssize_t ret = do_read(filp, buffer, length);
  vault_stats_op(&hw_vault.stats.reads, ret);
  return ret;
}

/**
 * do_write() - Copia um pacote completo do user-space e envia a ESP32.
 * @buff: Buffer de origem em espaco de usuario.
 * @len: Tamanho da escrita (deve ser exatamente sizeof(struct vault_packet)).
 *
 * Context: Contexto de processo (pode dormir).
 * Return: Numero de bytes enviados em sucesso ou errno negativo em falha.
 */
static ssize_t do_write(const char __user *buff, size_t len) {
  struct vault_packet packet;
  if (!hw_vault.serial_file) {
    return -ENODEV;
  }
  if (len != sizeof(struct vault_packet)) {
    pr_err("[HW VAULT]: Tamanho invalido (%zu)\n", len);
    return -EINVAL;
  }
  if (copy_from_user(&packet, buff, sizeof(packet)) != 0) {
    memzero_explicit(&packet, sizeof(packet));
    return -EFAULT;
  }
  int ret = vault_monitor_send(&packet);
  memzero_explicit(&packet, sizeof(packet));

  return ret < 0 ? ret : (ssize_t)sizeof(packet);
}

/**
 * device_write() - Callback write() de /dev/hw_vault com contabilizacao.
 * @filp: Estrutura do arquivo aberto.
 * @buff: Buffer de origem em espaco de usuario.
 * @len: Quantidade de bytes a enviar.
 * @off: Ignorado (dispositivo de fluxo).
 *
 * Context: Contexto de processo (pode dormir).
 * Return: Numero de bytes enviados ou errno negativo.
 */
ssize_t device_write(struct file *filp, const char __user *buff, size_t len, loff_t *off) {
  ssize_t ret = do_write(buff, len);
  vault_stats_op(&hw_vault.stats.writes, ret);
  return ret;
}

const struct file_operations fops = {
    .owner = THIS_MODULE,
    .open = device_open,
    .read = device_read,
    .write = device_write,
    .release = device_release,
    .unlocked_ioctl = device_ioctl,
    .compat_ioctl = compat_ptr_ioctl,
};
