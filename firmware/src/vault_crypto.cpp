#include "vault_crypto.h"
#include <Arduino.h>
#include <Preferences.h>
#include <esp_system.h>
#include <mbedtls/gcm.h>
#include <string.h>

// Chave AES-256 (32 bytes), mantida so em RAM depois do init.
//
// LIMITACAO (decisao da issue #12): a chave e gerada na primeira
// inicializacao e guardada na NVS, ou seja, no mesmo flash dos dados. Quem
// tiver acesso fisico ao flash consegue ler chave e dados. Para proteger de
// verdade seria preciso flash encryption/eFuse, que e irreversivel.
static uint8_t key[32];
static bool key_ready = false;

bool vault_crypto_init() {
  Preferences prefs;
  if (!prefs.begin("vault", false))
    return false;

  // Ja existe chave gravada: so carrega.
  if (prefs.getBytesLength("aeskey") == sizeof(key)) {
    prefs.getBytes("aeskey", key, sizeof(key));
  } else {
    // Primeira inicializacao: gera a chave com o gerador aleatorio do HW.
    for (size_t i = 0; i < sizeof(key); i += 4) {
      uint32_t r = esp_random();
      memcpy(&key[i], &r, 4);
    }
    if (prefs.putBytes("aeskey", key, sizeof(key)) != sizeof(key)) {
      prefs.end();
      return false;
    }
  }

  prefs.end();
  key_ready = true;
  return true;
}

bool vault_encrypt(const struct vault_entry *entry,
                   uint8_t blob[VAULT_BLOB_SIZE]) {
  if (!key_ready)
    return false;

  // Posicoes dentro do blob.
  uint8_t *iv = blob;
  uint8_t *tag = blob + VAULT_CRYPTO_IV_SIZE;
  uint8_t *cipher = tag + VAULT_CRYPTO_TAG_SIZE;

  // IV novo a cada gravacao (nunca reutilizar IV com a mesma chave no GCM).
  for (size_t i = 0; i < VAULT_CRYPTO_IV_SIZE; i += 4) {
    uint32_t r = esp_random();
    memcpy(&iv[i], &r, 4);
  }

  mbedtls_gcm_context ctx;
  mbedtls_gcm_init(&ctx);

  int rc = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, 256);
  if (rc == 0) {
    rc = mbedtls_gcm_crypt_and_tag(
        &ctx, MBEDTLS_GCM_ENCRYPT, sizeof(struct vault_entry), iv,
        VAULT_CRYPTO_IV_SIZE, NULL, 0, (const uint8_t *)entry, cipher,
        VAULT_CRYPTO_TAG_SIZE, tag);
  }

  mbedtls_gcm_free(&ctx);
  return rc == 0;
}

bool vault_decrypt(const uint8_t blob[VAULT_BLOB_SIZE],
                   struct vault_entry *entry) {
  memset(entry, 0, sizeof(*entry));
  if (!key_ready)
    return false;

  const uint8_t *iv = blob;
  const uint8_t *tag = blob + VAULT_CRYPTO_IV_SIZE;
  const uint8_t *cipher = tag + VAULT_CRYPTO_TAG_SIZE;

  mbedtls_gcm_context ctx;
  mbedtls_gcm_init(&ctx);

  int rc = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, 256);
  if (rc == 0) {
    // Confere a tag antes de liberar o texto claro: se o dado foi adulterado,
    // retorna erro e nao entrega nada.
    rc = mbedtls_gcm_auth_decrypt(&ctx, sizeof(struct vault_entry), iv,
                                  VAULT_CRYPTO_IV_SIZE, NULL, 0, tag,
                                  VAULT_CRYPTO_TAG_SIZE, cipher,
                                  (uint8_t *)entry);
  }

  mbedtls_gcm_free(&ctx);
  if (rc != 0)
    memset(entry, 0, sizeof(*entry));
  return rc == 0;
}
