#define VAULT_MONITOR
#define VAULT_NONCE_SIZE 16
#define VAULT_HMAC_SIZE 32

#include <crypto/hash.h>
#include <linux/atomic.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/mutex.h>
#include <linux/string.h>

#include "../common/vault_protocol.h"
#include "../include/hw_vault.h"
#include "../include/monitor_helpers.h"
#include "../include/vault_monitor.h"

static struct mutex monitor_lock;
static atomic_t already_open = ATOMIC_INIT(0);

/*
 * Encerra a sessao na ESP: um HANDSHAKE com payload zerado pede um desafio novo,
 * e a ESP derruba a sessao anterior. E enviado sempre, ao abrir e ao fechar, e
 * nao so quando o login foi feito por ioctl: um programa que autenticou mandando
 * pacotes direto por write/read tambem deixaria a sessao aberta para o proximo.
 * Chamar com monitor_lock travado.
 */
static void esp_logout_locked(void) {
  struct vault_packet pkt;

  build_packet(&pkt, VAULT_CMD_HANDSHAKE, VAULT_OK, 0, NULL);
  if (vault_send_packet(&pkt) == 0)
    vault_recv_packet(false); /* a resposta e o desafio novo: so descarta */
  reset_rx_state();
  memzero_explicit(&pkt, sizeof(pkt));
}

bool vault_monitor_in_use(void) {
  return atomic_read(&already_open) != 0;
}

int vault_monitor_lock(void) {
  return mutex_lock_interruptible(&monitor_lock) ? -ERESTARTSYS : 0;
}

void vault_monitor_unlock(void) {
  mutex_unlock(&monitor_lock);
}

void vault_monitor_init(void) {
  mutex_init(&monitor_lock);
}

void vault_monitor_destroy(void) {
  mutex_destroy(&monitor_lock);
}

int vault_monitor_acquire(void) {
  int ret;

  if (atomic_cmpxchg(&already_open, 0, 1))
    return -EBUSY;

  mutex_lock(&monitor_lock);

  hw_vault.serial_file = filp_open(hw_vault.port, O_RDWR | O_NOCTTY | O_NONBLOCK, 0);
  if (IS_ERR(hw_vault.serial_file)) {
    int err = PTR_ERR(hw_vault.serial_file);
    hw_vault.serial_file = NULL;
    atomic_set(&already_open, 0);
    mutex_unlock(&monitor_lock);
    return err;
  }

  ret = configure_serial(hw_vault.serial_file, BAUDRATE);
  if (ret < 0) {
    filp_close(hw_vault.serial_file, NULL);
    hw_vault.serial_file = NULL;
    atomic_set(&already_open, 0);
    mutex_unlock(&monitor_lock);
    return ret;
  };

  drain_serial_rx(hw_vault.serial_file);
  reset_rx_state();
  esp_logout_locked();
  logout();

  mutex_unlock(&monitor_lock);
  return 0;
}

void vault_monitor_release(void) {
  mutex_lock(&monitor_lock);

  if (hw_vault.serial_file != NULL && !IS_ERR(hw_vault.serial_file)) {
    esp_logout_locked();
    filp_close(hw_vault.serial_file, NULL);
    hw_vault.serial_file = NULL;
  }
  reset_rx_state();
  logout();
  mutex_unlock(&monitor_lock);
  atomic_set(&already_open, 0);
}

int vault_monitor_send(const struct vault_packet *pkt) {
  if (mutex_lock_interruptible(&monitor_lock))
    return -ERESTARTSYS;
  int ret = vault_send_packet(pkt);
  mutex_unlock(&monitor_lock);
  return ret;
}

ssize_t vault_monitor_recv_bytes(uint8_t *kbuf, size_t max_len, bool nonblock) {
  if (max_len == 0)
    return 0;

  if (mutex_lock_interruptible(&monitor_lock))
    return -ERESTARTSYS;

  if (!hw_vault.serial_file) {
    mutex_unlock(&monitor_lock);
    return -ENODEV;
  }

  if (hw_vault.rx_ready == 0) {
    int ret = vault_recv_packet(nonblock);
    if (ret < 0) {
      mutex_unlock(&monitor_lock);
      return ret;
    }
    hw_vault.rx_ready = sizeof(struct vault_packet);
    hw_vault.rx_offset = 0;
  }

  size_t available = hw_vault.rx_ready - hw_vault.rx_offset;
  size_t to_copy = (max_len < available) ? max_len : available;
  memcpy(kbuf, hw_vault.rx_buf + hw_vault.rx_offset, to_copy);
  hw_vault.rx_offset += to_copy;
  if (hw_vault.rx_offset >= hw_vault.rx_ready) {
    reset_rx_state();
  }
  mutex_unlock(&monitor_lock);
  return (ssize_t)to_copy;
}

int vault_monitor_transact(struct vault_packet *req, struct vault_packet *res) {
  if (mutex_lock_interruptible(&monitor_lock))
    return -ERESTARTSYS;
  if (req->cmd != VAULT_CMD_STATUS && !hw_vault.authenticated) {
    mutex_unlock(&monitor_lock);
    return -EACCES;
  }
  int ret = transact_locked(req, res);
  mutex_unlock(&monitor_lock);
  return ret;
}

int vault_monitor_authenticate(void) {
  struct vault_packet tx, rx;
  struct crypto_shash *tfm;
  uint8_t nonce[VAULT_NONCE_SIZE];
  uint8_t hmac[VAULT_HMAC_SIZE];
  int ret;
  if (mutex_lock_interruptible(&monitor_lock))
    return -ERESTARTSYS;
  hw_vault.authenticated = 0;
  build_packet(&tx, VAULT_CMD_HANDSHAKE, VAULT_OK, 0, NULL);
  ret = transact_locked(&tx, &rx);
  if (ret < 0)
    goto out_unlock;
  if (rx.status != VAULT_OK) {
    ret = -EACCES;
    goto out_unlock;
  }
  memcpy(nonce, rx.payload, VAULT_NONCE_SIZE);
  tfm = crypto_alloc_shash("hmac(sha256)", 0, 0);

  if (IS_ERR(tfm)) {
    ret = PTR_ERR(tfm);
    goto out_unlock;
  }

  ret = crypto_shash_setkey(tfm, (const u8 *)hw_vault.secret, strlen(hw_vault.secret));
  if (ret == 0) {
    ret = crypto_shash_tfm_digest(tfm, nonce, VAULT_NONCE_SIZE, hmac);
  }
  crypto_free_shash(tfm);
  if (ret < 0)
    goto out_unlock;

  build_packet(&tx, VAULT_CMD_HANDSHAKE, VAULT_OK, 0, NULL);
  memcpy(tx.payload, hmac, VAULT_HMAC_SIZE);
  tx.checksum = vault_calc_checksum(&tx);
  ret = transact_locked(&tx, &rx);
  if (ret == 0) {
    if (rx.status == VAULT_OK)
      hw_vault.authenticated = 1;
    else
      ret = -EACCES;
  }

out_unlock:
  memzero_explicit(&tx, sizeof(tx));
  memzero_explicit(&rx, sizeof(rx));
  memzero_explicit(nonce, sizeof(nonce));
  memzero_explicit(hmac, sizeof(hmac));
  mutex_unlock(&monitor_lock);
  return ret;
}
