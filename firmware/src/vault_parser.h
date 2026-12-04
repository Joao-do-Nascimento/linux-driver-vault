#ifndef VAULT_PARSER_H
#define VAULT_PARSER_H

// Parser de pacotes da serial (issue #9).
//
// Recebe bytes da Serial um a um, sem bloquear, e monta um vault_packet de
// 348 bytes (ver common/README.md). Quando o pacote esta completo, valida,
// despacha para o handler do comando e envia a resposta.

#include "vault_protocol.h"

// Chame uma vez no setup(), depois de Serial.begin().
void vault_parser_init();

// Chame a cada volta do loop(). Le os bytes disponiveis na Serial.
void vault_parser_poll();

#endif
