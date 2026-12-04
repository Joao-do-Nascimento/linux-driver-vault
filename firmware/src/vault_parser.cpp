#include "vault_parser.h"
#include <Arduino.h>
#include <string.h>

// Se o pacote comecou e parou de chegar por esse tempo, descarta e volta a
// procurar o magic (ressincroniza).
#define VAULT_PACKET_TIMEOUT_MS 1000

// Estados da maquina de leitura.
enum parser_state {
  STATE_WAIT_MAGIC, // procurando os 4 bytes do magic
  STATE_READ_REST   // lendo os 344 bytes restantes do pacote
};

static parser_state state = STATE_WAIT_MAGIC;
static vault_packet rx;          // pacote em montagem
static size_t rx_len = 0;        // bytes ja recebidos em rx
static size_t magic_idx = 0;     // quantos bytes do magic ja casaram
static unsigned long last_byte_ms = 0;

// Estado da sessao (reiniciado quando a ESP reinicia, o que acontece ao
// abrir a serial USB por causa do DTR/RTS).
static bool authenticated = false;
static uint8_t active_slot = 0;

// ---------------------------------------------------------------------------
// Envio da resposta
// ---------------------------------------------------------------------------

// Monta e envia a resposta com o mesmo cmd/slot da requisicao.
// 'payload' pode ser NULL quando a resposta nao tem dados.
static void send_response(uint8_t cmd, uint8_t status, uint8_t slot,
                          const uint8_t *payload, uint16_t payload_len) {
  vault_packet tx;
  memset(&tx, 0, sizeof(tx)); // bytes nao usados do payload ficam em 0x00

  tx.magic = VAULT_MAGIC;
  tx.cmd = cmd;
  tx.status = status;
  tx.slot = slot;
  tx.payload_len = payload_len;
  if (payload && payload_len <= sizeof(tx.payload))
    memcpy(tx.payload, payload, payload_len);
  tx.checksum = vault_calc_checksum(&tx);

  Serial.write((const uint8_t *)&tx, sizeof(tx));
}

// ---------------------------------------------------------------------------
// Handlers dos comandos
// ---------------------------------------------------------------------------

// Os comandos de dados (WRITE, READ, DELETE, CLEAR) dependem da NVS (#11) e o
// handshake definitivo da issue #10. Por enquanto:
//   - HANDSHAKE marca a sessao como autenticada (nivel 1 do README);
//   - SET_SLOT e STATUS ja funcionam;
//   - os demais respondem ERR_INVALID ate a #11 ser feita.

static void handle_handshake(const vault_packet *p) {
  authenticated = true;
  send_response(p->cmd, VAULT_OK, 0, NULL, 0);
}

static void handle_set_slot(const vault_packet *p) {
  if (!authenticated) {
    send_response(p->cmd, VAULT_ERR_AUTH, p->slot, NULL, 0);
    return;
  }
  if (p->slot >= VAULT_SLOTS) {
    send_response(p->cmd, VAULT_ERR_SLOT, p->slot, NULL, 0);
    return;
  }
  active_slot = p->slot;
  send_response(p->cmd, VAULT_OK, active_slot, NULL, 0);
}

static void handle_status(const vault_packet *p) {
  // Bitmask de slots ocupados (2 bytes, little-endian). Sem NVS ainda: 0.
  uint16_t occupied_mask = 0; // TODO(#11): preencher com o mapa real
  send_response(p->cmd, VAULT_OK, active_slot, (const uint8_t *)&occupied_mask,
                sizeof(occupied_mask));
}

static void handle_data_command(const vault_packet *p) {
  if (!authenticated) {
    send_response(p->cmd, VAULT_ERR_AUTH, p->slot, NULL, 0);
    return;
  }
  // TODO(#11): gravar/ler/remover/limpar na NVS usando vault_encrypt/decrypt.
  send_response(p->cmd, VAULT_ERR_INVALID, p->slot, NULL, 0);
}

// ---------------------------------------------------------------------------
// Validacao e despacho
// ---------------------------------------------------------------------------

static void process_packet(const vault_packet *p) {
  // payload_len maior que o buffer: rejeita.
  if (p->payload_len > sizeof(p->payload)) {
    send_response(p->cmd, VAULT_ERR_INVALID, p->slot, NULL, 0);
    return;
  }

  // CRC-16 sobre os 346 primeiros bytes.
  if (vault_calc_checksum(p) != p->checksum) {
    send_response(p->cmd, VAULT_ERR_CHECKSUM, p->slot, NULL, 0);
    return;
  }

  // Despacha por comando.
  switch (p->cmd) {
  case VAULT_CMD_HANDSHAKE:
    handle_handshake(p);
    break;
  case VAULT_CMD_SET_SLOT:
    handle_set_slot(p);
    break;
  case VAULT_CMD_STATUS:
    handle_status(p);
    break;
  case VAULT_CMD_WRITE:
  case VAULT_CMD_READ:
  case VAULT_CMD_DELETE:
  case VAULT_CMD_CLEAR:
    handle_data_command(p);
    break;
  default: // comando desconhecido
    send_response(p->cmd, VAULT_ERR_INVALID, p->slot, NULL, 0);
    break;
  }
}

// ---------------------------------------------------------------------------
// Maquina de estados
// ---------------------------------------------------------------------------

static void reset_parser() {
  state = STATE_WAIT_MAGIC;
  magic_idx = 0;
  rx_len = 0;
}

// Processa um byte recebido.
static void feed_byte(uint8_t b) {
  uint8_t *raw = (uint8_t *)&rx;

  if (state == STATE_WAIT_MAGIC) {
    // Compara com o magic em little-endian: 31 54 4C 56.
    uint8_t expected = (uint8_t)(VAULT_MAGIC >> (8 * magic_idx));
    if (b == expected) {
      raw[magic_idx++] = b;
    } else {
      // Lixo: recomeca. Se o byte for o primeiro do magic, ja conta como 1.
      magic_idx = (b == (uint8_t)VAULT_MAGIC) ? 1 : 0;
      if (magic_idx == 1)
        raw[0] = b;
    }

    if (magic_idx == sizeof(uint32_t)) {
      rx_len = sizeof(uint32_t);
      state = STATE_READ_REST;
    }
    return;
  }

  // STATE_READ_REST: acumula ate completar o pacote.
  raw[rx_len++] = b;
  if (rx_len == sizeof(vault_packet)) {
    process_packet(&rx);
    reset_parser();
  }
}

void vault_parser_init() {
  authenticated = false;
  active_slot = 0;
  reset_parser();
}

void vault_parser_poll() {
  // Pacote incompleto parado: descarta e ressincroniza.
  if (state == STATE_READ_REST &&
      millis() - last_byte_ms > VAULT_PACKET_TIMEOUT_MS) {
    reset_parser();
  }

  while (Serial.available() > 0) {
    feed_byte((uint8_t)Serial.read());
    last_byte_ms = millis();
  }
}
