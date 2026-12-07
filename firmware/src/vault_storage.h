#ifndef VAULT_STORAGE_H
#define VAULT_STORAGE_H

// Armazenamento dos slots na NVS (issue #11).
//
// Namespace "vault", uma chave por slot ("slot0", "slot1", ...). O que vai
// para a NVS e sempre o blob cifrado de vault_crypto.h: esta camada so lida
// com bytes, e a senha nunca fica em texto claro no flash.
//
// Todas as funcoes retornam um codigo de enum VAULT_STATUS.

#include "vault_protocol.h"
#include <stdint.h>

// Grava a entry (cifrada) no slot. Sobrescreve se o slot ja estiver ocupado.
// ERR_SLOT: slot invalido | ERR_FULL: sem espaco na NVS | ERR_INVALID: erro de
// cifra.
uint8_t vault_storage_write(uint8_t slot, const struct vault_entry *entry);

// Le e decifra o slot. ERR_EMPTY se vazio; ERR_INVALID se o dado foi
// adulterado (a tag de autenticacao nao confere).
uint8_t vault_storage_read(uint8_t slot, struct vault_entry *entry);

// Remove um slot. ERR_EMPTY se ele ja estava vazio.
uint8_t vault_storage_delete(uint8_t slot);

// Remove todos os slots.
uint8_t vault_storage_clear();

// Bitmask dos slots ocupados (bit i = 1 significa slot i ocupado).
uint16_t vault_storage_occupied_mask();

#endif
