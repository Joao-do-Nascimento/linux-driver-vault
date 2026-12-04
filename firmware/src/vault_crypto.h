#ifndef VAULT_CRYPTO_H
#define VAULT_CRYPTO_H

// Criptografia das credenciais (issue #12).
//
// Usa AES-256-GCM via mbedtls. Na ESP32 o mbedtls usa o acelerador de
// hardware de AES, e o GCM cifra e autentica ao mesmo tempo (detecta dado
// adulterado).
//
// Formato do blob guardado (o que a NVS da issue #11 vai gravar):
//
//   [ iv (12 B) | tag (16 B) | dado cifrado (sizeof(vault_entry)) ]

#include "vault_protocol.h"
#include <stdint.h>

#define VAULT_CRYPTO_IV_SIZE 12
#define VAULT_CRYPTO_TAG_SIZE 16

// Tamanho total do blob cifrado de uma vault_entry.
#define VAULT_BLOB_SIZE                                                        \
  (VAULT_CRYPTO_IV_SIZE + VAULT_CRYPTO_TAG_SIZE + sizeof(struct vault_entry))

// Carrega a chave da NVS. Na primeira inicializacao, gera uma nova com
// esp_random() e grava. Retorna false se a NVS falhar.
bool vault_crypto_init();

// Cifra a entry inteira (servico, usuario e senha) em 'blob'.
// Gera um IV novo a cada chamada. Retorna false em erro.
bool vault_encrypt(const struct vault_entry *entry, uint8_t blob[VAULT_BLOB_SIZE]);

// Decifra 'blob' para 'entry'. Retorna false se a tag nao confere
// (dado adulterado ou chave errada); nesse caso 'entry' fica zerada.
bool vault_decrypt(const uint8_t blob[VAULT_BLOB_SIZE], struct vault_entry *entry);

#endif
