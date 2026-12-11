#ifndef VAULT_AUTH_H
#define VAULT_AUTH_H

// Handshake e autenticacao (issue #10).
//
// Usa desafio e resposta (challenge-response) com HMAC-SHA256 e um segredo
// compartilhado. O segredo nunca trafega na serial e cada desafio e novo, entao
// gravar a conversa nao permite repetir o handshake.
//
// Fluxo, com o comando VAULT_CMD_HANDSHAKE nos dois passos:
//
//   1. Host -> ESP: payload zerado (pede um desafio).
//      ESP -> Host: VAULT_OK, payload = nonce de 16 bytes.
//   2. Host -> ESP: payload = HMAC-SHA256(segredo, nonce), 32 bytes.
//      ESP -> Host: VAULT_OK e sessao autenticada, ou VAULT_ERR_AUTH.
//
// O estado "autenticado" so existe na RAM: reiniciar a placa zera a sessao.
// Fechar e reabrir a serial NAO reinicia a placa (testado com CP2102 no Linux),
// entao a sessao continua valida entre aberturas da porta.

#include "vault_protocol.h"
#include <stddef.h>
#include <stdint.h>

#define VAULT_NONCE_SIZE 16
#define VAULT_HMAC_SIZE 32

// true se o handshake foi concluido com sucesso.
bool vault_auth_is_authenticated();

// Volta ao estado "nao autenticado" e descarta qualquer desafio pendente.
void vault_auth_reset();

// Processa um pacote de HANDSHAKE. 'req' e o payload da requisicao
// (sizeof(vault_packet::payload) bytes). Em caso de VAULT_OK com desafio,
// preenche 'resp' e 'resp_len' (em bytes). Retorna o status da resposta.
uint8_t vault_auth_handshake(const uint8_t *req, uint8_t *resp,
                             size_t *resp_len);

#endif
