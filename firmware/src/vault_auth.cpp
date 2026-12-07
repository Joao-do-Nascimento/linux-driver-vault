#include "vault_auth.h"
#include <esp_system.h>
#include <mbedtls/md.h>
#include <string.h>

// O segredo vem de vault_secret.h (ignorado pelo git). Se ele nao existir,
// usa o exemplo, so para o projeto compilar.
#if __has_include("vault_secret.h")
#include "vault_secret.h"
#else
#warning "vault_secret.h nao encontrado: usando o segredo de exemplo"
#include "vault_secret.example.h"
#endif

static bool authenticated = false;
static bool challenge_pending = false;
static uint8_t nonce[VAULT_NONCE_SIZE];

bool vault_auth_is_authenticated() { return authenticated; }

void vault_auth_reset() {
  authenticated = false;
  challenge_pending = false;
}

// Compara em tempo constante (nao revela em qual byte a diferenca esta).
static bool equal_const_time(const uint8_t *a, const uint8_t *b, size_t len) {
  uint8_t diff = 0;
  for (size_t i = 0; i < len; i++)
    diff |= a[i] ^ b[i];
  return diff == 0;
}

// Passo 1: gera um nonce novo com o gerador aleatorio do hardware.
static uint8_t issue_challenge(uint8_t *resp, size_t *resp_len) {
  for (size_t i = 0; i < VAULT_NONCE_SIZE; i += 4) {
    uint32_t r = esp_random();
    memcpy(&nonce[i], &r, 4);
  }
  challenge_pending = true;
  memcpy(resp, nonce, VAULT_NONCE_SIZE);
  *resp_len = VAULT_NONCE_SIZE;
  return VAULT_OK;
}

// Passo 2: confere a resposta do host contra o HMAC esperado.
static uint8_t check_response(const uint8_t *req) {
  uint8_t expected[VAULT_HMAC_SIZE];

  // O desafio vale uma unica tentativa.
  challenge_pending = false;

  const mbedtls_md_info_t *sha256 = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (mbedtls_md_hmac(sha256, (const uint8_t *)VAULT_SECRET,
                      strlen(VAULT_SECRET), nonce, VAULT_NONCE_SIZE,
                      expected) != 0)
    return VAULT_ERR_INVALID;

  if (!equal_const_time(req, expected, VAULT_HMAC_SIZE))
    return VAULT_ERR_AUTH;

  authenticated = true;
  return VAULT_OK;
}

uint8_t vault_auth_handshake(const uint8_t *req, uint8_t *resp,
                             size_t *resp_len) {
  *resp_len = 0;

  // Um novo handshake sempre derruba a sessao anterior.
  authenticated = false;

  // Payload zerado nos primeiros 32 bytes = pedido de desafio.
  uint8_t zeros[VAULT_HMAC_SIZE] = {0};
  if (equal_const_time(req, zeros, VAULT_HMAC_SIZE))
    return issue_challenge(resp, resp_len);

  // Resposta sem desafio pendente nao e valida.
  if (!challenge_pending)
    return VAULT_ERR_AUTH;

  return check_response(req);
}
