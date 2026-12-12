# Contratos Compartilhados (`common/`)

Este diretório define os contratos binários compartilhados entre o **Driver de Kernel (`driver/`)**, a **Aplicação User-Space (`app/`)** e o **Firmware da ESP32 (`firmware/`)**.

---

## 1. Visão Geral e Inclusão nos Builds

Os contratos são divididos em dois headers para respeitar a fronteira de cada ambiente:

| Header | Quem inclui | Finalidade |
| :--- | :--- | :--- |
| [`vault_protocol.h`](vault_protocol.h) | Kernel, App e ESP32 | Estruturas do frame serial (`vault_entry`, `vault_packet`), comandos, códigos de status e CRC-16. |
| [`vault_ioctl.h`](vault_ioctl.h) | Kernel e App *(nunca ESP32)* | Comandos `ioctl` do character device `/dev/hw_vault` e structs de controle (`vault_status`, `vault_read_req`). |

### Flags de inclusão nos builds

- **Driver (Kernel Module)** — em [`driver/Makefile`](../driver/Makefile):
  ```makefile
  ccflags-y += -I$(src)/../common
  ```
- **Firmware (ESP32 / PlatformIO)** — em [`firmware/platformio.ini`](../firmware/platformio.ini):
  ```ini
  build_flags = -I../common
  ```
- **Aplicação User-Space (`gcc`)**:
  ```bash
  gcc -Wall -Wextra -Icommon ...
  ```

Ambos os headers usam `#ifdef __KERNEL__` para selecionar automaticamente os cabeçalhos do kernel (`<linux/types.h>`, `<linux/stddef.h>`, `<linux/ioctl.h>`) ou de espaço de usuário/microcontrolador (`<stdint.h>`, `<stddef.h>`, `<sys/ioctl.h>`).

---

## 2. Protocolo Serial Binário (`vault_protocol.h`)

### 2.1 Transporte e Convenções

- **Interface UART:** 8N1 (8 bits de dados, sem paridade, 1 stop bit), **modo raw** (sem tradução de `\r`/`\n`, sem controle de fluxo por software nem eco).
- **Baudrate:** definido em `BAUDRATE` (atualmente `115200`).
- **Ordem de bytes (Endianness):** **little-endian** em todos os campos multibyte (`magic`, `checksum` e campos internos de resposta), nativo tanto em `x86_64` quanto na ESP32 (Xtensa).
- **Modelo de comunicação:** **Mestre-Escravo (*Request → Response*)** — o Driver envia uma requisição fixa de **346 bytes** e a ESP32 responde com um pacote de **346 bytes**. O firmware nunca transmite frames não solicitados em operação normal.
- **Handshake (desafio e resposta):** em dois passos, usando `VAULT_CMD_HANDSHAKE` nos dois (detalhes na seção 2.9). Qualquer comando protegido enviado antes do handshake retorna `VAULT_ERR_AUTH`.

### 2.2 Constantes do Protocolo

| Constante | Valor | Descrição |
| :--- | :--- | :--- |
| `VAULT_MAGIC` | `0x564C5431U` | Assinatura `"VLT1"` em ASCII (`31 54 4C 56` no barramento em little-endian). |
| `VAULT_SLOTS` | `16` | Quantidade total de slots no cofre (índices válidos: `0` a `15`). |
| `VAULT_RX_TIMEOUT` | `500` | Timeout de recepção de frame parcial (em ms). |
| `VAULT_ENTRY_LABEL_SIZE` | `40` | Tamanho máximo do campo `label` (incluindo `\0` quando aplicável). |
| `VAULT_ENTRY_USERNAME_SIZE` | `40` | Tamanho máximo do campo `username`. |
| `VAULT_ENTRY_PASSWORD_SIZE` | `256` | Tamanho máximo do campo `password` (múltiplo de 16 bytes para AES). |

### 2.3 Estrutura `struct vault_entry` (336 bytes, `packed`)

Todas as structs de protocolo usam `__attribute__((packed))` para eliminar *padding* entre arquiteturas diferentes.

| Offset | Tamanho | Tipo | Campo | Descrição |
| :--- | :--- | :--- | :--- | :--- |
| `0..39` | 40 B | `char[40]` | `label` | Identificador/serviço da credencial. |
| `40..79` | 40 B | `char[40]` | `username` | Nome de usuário ou e-mail. |
| `80..335` | 256 B | `char[256]` | `password` | Senha associada. |

**Tamanho total:** `40 + 40 + 256 = 336` bytes.

### 2.4 Diagrama de Bytes e Estrutura `struct vault_packet` (346 bytes fixos, `packed`)

```text
Byte:   0   1   2   3     4      5      6       7        8 ... 343      344 345
      +---------------+------+--------+------+----------+--------------+----------+
      |     magic     | cmd  | status | slot | reserved |   payload    | checksum |
      |   (4 B, LE)   |(1 B) | (1 B)  |(1 B) |  (1 B)   |   (336 B)    |(2 B, LE) |
      +---------------+------+--------+------+----------+--------------+----------+
       31  54  4C  56                                                     CRC-16
```

| Offset | Tamanho | Tipo | Campo | Descrição |
| :--- | :--- | :--- | :--- | :--- |
| `0..3` | 4 B | `uint32_t` | `magic` | Sempre `VAULT_MAGIC` (`0x564C5431`, bytes `31 54 4C 56` em LE). |
| `4` | 1 B | `uint8_t` | `cmd` | Código do comando (`enum VAULT_COMMAND`). |
| `5` | 1 B | `uint8_t` | `status` | `0x00` na requisição; código de resposta (`enum VAULT_STATUS`) na resposta. |
| `6` | 1 B | `uint8_t` | `slot` | Índice do slot (`0..15`), ou `0x00` quando não aplicável. |
| `7` | 1 B | `uint8_t` | `reserved` | Reservado para alinhamento/uso futuro; sempre `0x00`. |
| `8..343` | 336 B | `uint8_t[336]` | `payload` | Dados do comando; bytes não utilizados preenchidos com `0x00`. |
| `344..345` | 2 B | `uint16_t` | `checksum` | CRC-16/CCITT-FALSE calculado sobre os bytes `0..343` (LE). |

**Tamanho total fixo do frame:** `4 + 1 + 1 + 1 + 1 + 336 + 2 = 346` bytes.

### 2.5 Algoritmo de Checksum (`CRC-16/CCITT-FALSE`), Regras do Parser e Helpers Inline

- **Parâmetros do CRC:**
  - Polinômio: `0x1021` ($x^{16} + x^{12} + x^5 + 1$)
  - Valor inicial: `0xFFFF`
  - Reflexão de entrada/saída: não (`false`)
  - XOR final: `0x0000`
  - Escopo do cálculo: bytes `0` a `343` inclusive (`offsetof(struct vault_packet, checksum) == 344`).
- **Passos do parser (Driver e Firmware):**
  1. Sincronizar no fluxo de bytes buscando a sequência `31 54 4C 56` (`VAULT_MAGIC` em little-endian).
  2. Ler os `342` bytes restantes até completar exatamente `346` bytes (descartando o frame incompleto se exceder `VAULT_RX_TIMEOUT`).
  3. Calcular o CRC-16 dos `344` primeiros bytes e comparar com `checksum`; na ESP32, se divergir, responder com `status = VAULT_ERR_CHECKSUM`.
- **Helpers `static inline` em [`vault_protocol.h`](vault_protocol.h):**
  - `vault_calc_checksum`: calcula o CRC-16/CCITT-FALSE dos bytes `0..343`.
  - `build_entry`: preenche `label`, `username` e `password` em uma `struct vault_entry`.
  - `transform_entry_to_payload` / `transform_payload_to_entry`: convertem entre `struct vault_entry` e `uint8_t payload[336]`.
  - `clear_packet`: zera toda a `struct vault_packet` (`memset`).
  - `build_packet`: valida parâmetros, monta a `struct vault_packet` completa e calcula o `checksum`.

### 2.6 Comandos (`enum VAULT_COMMAND`)

| Símbolo | Código | Uso de `slot` | Payload na Requisição | Payload na Resposta | Descrição |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `VAULT_CMD_HANDSHAKE` | `0x00` | Ignorado (`0`) | Passo 1: zerado. Passo 2: HMAC de 32 B | Passo 1: nonce de 16 B. Passo 2: zerado | Autentica a sessão (seção 2.9). |
| `VAULT_CMD_SET_SLOT` | `0x01` | `0..15` | Zerado | Zerado | Seleciona o slot ativo para operações subsequentes. |
| `VAULT_CMD_WRITE` | `0x02` | `0..15` | `struct vault_entry` (`336 B`) | Zerado | Grava/criptografa credencial no `slot` indicado. |
| `VAULT_CMD_READ` | `0x03` | `0..15` | Zerado | `struct vault_entry` (`336 B`) | Lê/descriptografa credencial do `slot` indicado. |
| `VAULT_CMD_DELETE` | `0x04` | `0..15` | Zerado | Zerado | Apaga a credencial armazenada no `slot`. |
| `VAULT_CMD_CLEAR` | `0x05` | Ignorado (`0`) | Zerado | Zerado | Apaga todos os slots do cofre. |
| `VAULT_CMD_STATUS` | `0x06` | Ignorado (`0`) | Zerado | Bitmask `uint16_t` de slots ocupados (bytes `0..1` do `payload`) | Consulta ocupação dos slots e estado da sessão. |

### 2.7 Códigos de Resposta (`enum VAULT_STATUS`)

| Símbolo | Código | Significado |
| :--- | :--- | :--- |
| `VAULT_OK` | `0x00` | Operação concluída com sucesso. |
| `VAULT_ERR_AUTH` | `0x01` | Sessão não autenticada (handshake não realizado). |
| `VAULT_ERR_SLOT` | `0x02` | Índice de slot fora da faixa válida (`>= VAULT_SLOTS`). |
| `VAULT_ERR_EMPTY` | `0x03` | Slot consultado ou removido está vazio. |
| `VAULT_ERR_FULL` | `0x04` | Cofre sem capacidade disponível para gravação. |
| `VAULT_ERR_CHECKSUM` | `0x05` | CRC-16 recebido não confere com o calculado. |
| `VAULT_ERR_INVALID` | `0x06` | Comando desconhecido, parâmetro inválido ou erro interno de NVS/criptografia. |

### 2.8 Exemplos de Troca (Requisição e Resposta)

#### Exemplo 1 — Handshake bem-sucedido (`VAULT_CMD_HANDSHAKE`)

Como o nonce muda a cada handshake, o CRC não é fixo. Fluxo (ver seção 2.9):

```text
Driver -> ESP32 : cmd=HANDSHAKE, payload = 32 x 0x00                (pede desafio)
ESP32  -> Driver: cmd=HANDSHAKE, status=OK, payload[0..15] = nonce
Driver -> ESP32 : cmd=HANDSHAKE, payload[0..31] = HMAC-SHA256(segredo, nonce)
ESP32  -> Driver: cmd=HANDSHAKE, status=OK                          (sessão autenticada)
```

#### Exemplo 2 — Seleção de slot (`VAULT_CMD_SET_SLOT`) válido (`slot = 3`) vs inválido (`slot = 20`)

- **Requisição válida (`slot = 3`, 346 bytes):**
  ```text
  Bytes 0..7    (hdr): 31 54 4C 56 | 01 | 00 | 03 | 00
  Bytes 8..343       : 336 × 0x00
  Bytes 344..345     : 39 6C  (CRC-16 = 0x6C39 em little-endian)
  ```
- **Resposta de sucesso (`status = VAULT_OK = 0x00`, 346 bytes):**
  ```text
  Bytes 0..7    (hdr): 31 54 4C 56 | 01 | 00 | 03 | 00
  Bytes 8..343       : 336 × 0x00
  Bytes 344..345     : 39 6C  (CRC-16 = 0x6C39 em little-endian)
  ```
- **Resposta de erro para `slot = 20` (`0x14`, `status = VAULT_ERR_SLOT = 0x02`, 346 bytes):**
  ```text
  Bytes 0..7    (hdr): 31 54 4C 56 | 01 | 02 | 14 | 00
  Bytes 8..343       : 336 × 0x00
  Bytes 344..345     : 7A F6  (CRC-16 = 0xF67A em little-endian)
  ```

### 2.9 Handshake e Autenticação (`VAULT_CMD_HANDSHAKE`)

Autenticação por **desafio e resposta** com **HMAC-SHA256** e um **segredo compartilhado** entre host e ESP32. O segredo nunca trafega na serial e cada desafio é novo, então repetir uma conversa gravada não autentica.

1. **Pedido de desafio:** o host envia `HANDSHAKE` com `payload` zerado (primeiros 32 bytes). A ESP32 responde `VAULT_OK` com um nonce aleatório de 16 bytes em `payload[0..15]` (gerado com `esp_random()`).
2. **Resposta ao desafio:** o host envia `HANDSHAKE` com `payload[0..31] = HMAC-SHA256(segredo, nonce)`. A ESP32 compara em tempo constante:
   - confere: sessão autenticada e resposta `VAULT_OK`;
   - não confere, ou não há desafio pendente: `VAULT_ERR_AUTH`. O desafio vale uma única tentativa.

Regras:
- Um novo `HANDSHAKE` sempre derruba a sessão anterior.
- O estado "autenticado" fica só na RAM da ESP32. Reiniciar a placa zera a sessão, mas fechar e reabrir a serial **não** reinicia a placa (testado com CP2102 no Linux). Por isso o driver manda um `HANDSHAKE` de passo 1 (que derruba a sessão atual) a cada `open` e a cada `close` de `/dev/hw_vault`: nenhum programa herda a sessão de outro.
- `SET_SLOT`, `WRITE`, `READ`, `DELETE` e `CLEAR` exigem sessão autenticada. `HANDSHAKE`, `STATUS` e pacotes com checksum errado não exigem.
- Pelo `ioctl`, o driver faz o handshake sozinho (`VAULT_IOC_HANDSHAKE`, com a crypto API do kernel e o parâmetro `secret=`) e só libera as operações depois dele; antes, devolve `-EACCES`.

**Segredo:** no firmware é uma constante de build, definida em `firmware/include/vault_secret.h` (ignorado pelo git; o modelo é `vault_secret.example.h`). No driver é o parâmetro `secret=` do módulo (padrão: o segredo de exemplo). Os dois precisam ser iguais. Nenhum segredo real é commitado.

---

## 3. Interface `ioctl` (`/dev/hw_vault`, `vault_ioctl.h`)

- **Número mágico (`VAULT_IOC_MAGIC`):** `0xE0` (verificado como livre em `Documentation/userspace-api/ioctl/ioctl-number.rst` do Linux 6.18.65).
- **Limite de comandos (`VAULT_IOC_MAXNR`):** `7`.

### 3.1 Estruturas Auxiliares

#### `struct vault_status`
Retornada por `VAULT_IOC_STATUS`:
- `uint8_t connected`: `1` se a porta serial está aberta e comunicando; `0` caso contrário.
- `uint8_t authenticated`: `1` se o handshake foi concluído com sucesso; `0` caso contrário.
- `uint8_t active_slot`: slot ativo atual (`0..15`).
- `uint8_t reserved`: byte explícito de alinhamento (evita vazamento de padding não inicializado via `copy_to_user`).
- `uint16_t occupied_mask`: bitmap de 16 bits indicando os slots ocupados na ESP32 (bit `i = 1` significa slot `i` ocupado).

#### `struct vault_read_req`
Utilizada por `VAULT_IOC_READ_ENTRY` (`_IOWR`):
- `uint8_t slot`: *(entrada)* índice do slot a ser lido (`0..15`).
- `struct vault_entry entry`: *(saída)* credencial preenchida pelo driver quando a leitura tem sucesso.

### 3.2 Tabela de Comandos `ioctl`

Em todos os comandos, a syscall `ioctl(fd, cmd, arg)` retorna **`0`** em caso de sucesso ou **`-1`** em caso de erro (com `errno` definido pelo retorno negativo do kernel no driver).

| Comando | `nr` | Direção (App ↔ Kernel) | Tipo do Argumento | Retorno (Sucesso / Erro) | `errno` possíveis |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `VAULT_IOC_HANDSHAKE` | `1` | `_IO` (sem dados) | — | `0` / `-1` | `ENODEV`, `EIO`, `ETIMEDOUT`, `EBADMSG`, `EACCES` |
| `VAULT_IOC_SET_SLOT` | `2` | `_IOW` (App → Kernel) | `uint8_t` (ponteiro) | `0` / `-1` | `EFAULT`, `EINVAL` (`slot >= 16`), `EACCES`, `EIO`, `ETIMEDOUT`, `EBADMSG` |
| `VAULT_IOC_WRITE_ENTRY` | `3` | `_IOW` (App → Kernel) | `struct vault_entry` | `0` / `-1` | `EFAULT`, `EINVAL`, `EACCES`, `ENOSPC`, `EIO`, `ETIMEDOUT`, `EBADMSG` |
| `VAULT_IOC_READ_ENTRY` | `4` | `_IOWR` (App ↔ Kernel) | `struct vault_read_req` | `0` / `-1` | `EFAULT`, `EINVAL`, `EACCES`, `ENOENT` (slot vazio), `EIO`, `ETIMEDOUT`, `EBADMSG` |
| `VAULT_IOC_DELETE_SLOT` | `5` | `_IOW` (App → Kernel) | `uint8_t` (ponteiro) | `0` / `-1` | `EFAULT`, `EINVAL`, `EACCES`, `ENOENT` (slot vazio), `EIO`, `ETIMEDOUT`, `EBADMSG` |
| `VAULT_IOC_CLEAR` | `6` | `_IO` (sem dados) | — | `0` / `-1` | `EACCES`, `EIO`, `ETIMEDOUT`, `EBADMSG` |
| `VAULT_IOC_STATUS` | `7` | `_IOR` (Kernel → App) | `struct vault_status` | `0` / `-1` | `EFAULT`, `EIO`, `ETIMEDOUT`, `EBADMSG` |

> **Observação geral de validação:** qualquer comando com `_IOC_TYPE(cmd) != VAULT_IOC_MAGIC` ou `_IOC_NR(cmd) > VAULT_IOC_MAXNR` deve retornar `-ENOTTY` (definindo `errno = ENOTTY` no user-space).

### Mapeamento `enum VAULT_STATUS` (ESP32) → `errno` (Linux)

| Status da ESP32 | `errno` sugerido no Driver |
| :--- | :--- |
| `VAULT_OK` | `0` (sucesso) |
| `VAULT_ERR_AUTH` | `-EACCES` |
| `VAULT_ERR_SLOT` | `-EINVAL` |
| `VAULT_ERR_EMPTY` | `-ENOENT` |
| `VAULT_ERR_FULL` | `-ENOSPC` |
| `VAULT_ERR_CHECKSUM` | `-EBADMSG` |
| `VAULT_ERR_INVALID` | `-EINVAL` ou `-EIO` |
