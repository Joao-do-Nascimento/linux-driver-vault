#include "vault_storage.h"
#include "vault_crypto.h"
#include <Preferences.h>
#include <stdio.h>
#include <string.h>

#define VAULT_NVS_NAMESPACE "vault"

// Monta o nome da chave do slot: "slot0", "slot1", ...
static void slot_key(uint8_t slot, char *key, size_t size) {
  snprintf(key, size, "slot%u", slot);
}

uint8_t vault_storage_write(uint8_t slot, const struct vault_entry *entry) {
  if (slot >= VAULT_SLOTS)
    return VAULT_ERR_SLOT;

  uint8_t blob[VAULT_BLOB_SIZE];
  if (!vault_encrypt(entry, blob))
    return VAULT_ERR_INVALID;

  Preferences prefs;
  if (!prefs.begin(VAULT_NVS_NAMESPACE, false))
    return VAULT_ERR_INVALID;

  char key[8];
  slot_key(slot, key, sizeof(key));
  size_t written = prefs.putBytes(key, blob, sizeof(blob));
  prefs.end();

  // putBytes retorna 0 quando nao consegue gravar (tipicamente NVS cheia).
  return written == sizeof(blob) ? VAULT_OK : VAULT_ERR_FULL;
}

uint8_t vault_storage_read(uint8_t slot, struct vault_entry *entry) {
  if (slot >= VAULT_SLOTS)
    return VAULT_ERR_SLOT;

  Preferences prefs;
  if (!prefs.begin(VAULT_NVS_NAMESPACE, true))
    return VAULT_ERR_INVALID;

  char key[8];
  slot_key(slot, key, sizeof(key));

  uint8_t blob[VAULT_BLOB_SIZE];
  size_t len = prefs.getBytesLength(key);
  if (len == 0) {
    prefs.end();
    return VAULT_ERR_EMPTY;
  }
  if (len != sizeof(blob)) { // tamanho inesperado: dado corrompido
    prefs.end();
    return VAULT_ERR_INVALID;
  }
  prefs.getBytes(key, blob, sizeof(blob));
  prefs.end();

  return vault_decrypt(blob, entry) ? VAULT_OK : VAULT_ERR_INVALID;
}

uint8_t vault_storage_delete(uint8_t slot) {
  if (slot >= VAULT_SLOTS)
    return VAULT_ERR_SLOT;

  Preferences prefs;
  if (!prefs.begin(VAULT_NVS_NAMESPACE, false))
    return VAULT_ERR_INVALID;

  char key[8];
  slot_key(slot, key, sizeof(key));
  bool existed = prefs.isKey(key);
  if (existed)
    prefs.remove(key);
  prefs.end();

  return existed ? VAULT_OK : VAULT_ERR_EMPTY;
}

uint8_t vault_storage_clear() {
  Preferences prefs;
  if (!prefs.begin(VAULT_NVS_NAMESPACE, false))
    return VAULT_ERR_INVALID;

  // Remove so as chaves dos slots; a chave AES ("aeskey") precisa continuar.
  char key[8];
  for (uint8_t i = 0; i < VAULT_SLOTS; i++) {
    slot_key(i, key, sizeof(key));
    if (prefs.isKey(key))
      prefs.remove(key);
  }
  prefs.end();
  return VAULT_OK;
}

uint16_t vault_storage_occupied_mask() {
  Preferences prefs;
  if (!prefs.begin(VAULT_NVS_NAMESPACE, true))
    return 0;

  uint16_t mask = 0;
  char key[8];
  for (uint8_t i = 0; i < VAULT_SLOTS; i++) {
    slot_key(i, key, sizeof(key));
    if (prefs.isKey(key))
      mask |= (uint16_t)(1U << i);
  }
  prefs.end();
  return mask;
}
