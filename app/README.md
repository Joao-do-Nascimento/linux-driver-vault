# Aplicação User-Space (`app/`)

Cliente de linha de comando (`vault_cli`) que usa o cofre pelo character device `/dev/hw_vault`, com as chamadas `open`, `ioctl`, `read` e `close`. As estruturas e os comandos `ioctl` vêm de [`common/vault_ioctl.h`](../common/vault_ioctl.h) e [`common/vault_protocol.h`](../common/vault_protocol.h).

## Compilação

Da raiz do projeto:

```bash
make app_build   # gera app/vault_cli
make app_clean   # remove o binário
```

Ou dentro de `app/` com `make` e `make clean`. O binário é compilado com `-Wall -Wextra` e, em host Linux, ligado com `-static`: a VM roda só o BusyBox, sem libc. A pasta do projeto é compartilhada com a VM por 9p, então o binário aparece direto lá dentro.

## Uso

```text
vault_cli <comando> [argumentos]

  handshake                       autentica com a ESP e mostra o resultado
  slot <n>                        seleciona o slot ativo (0 a 15)
  set <servico> <usuario> [slot]  grava uma credencial (pede a senha)
  get <slot>                      mostra a credencial do slot
  rm <slot>                       remove a credencial do slot
  clear [--yes]                   apaga todos os slots
  status                          conexão, sessão e slots ocupados
  stats                           estatísticas do driver (/proc/hw_vault)
```

Exemplos:

```bash
./vault_cli handshake
./vault_cli set github walancy 3        # pede a senha sem eco
printf 'minha-senha\n' | ./vault_cli set email joao 4   # senha pelo stdin
./vault_cli get 3
./vault_cli rm 3
./vault_cli clear                       # pede confirmação; em script: clear --yes
./vault_cli status
./vault_cli stats
```

Para testar com outro dispositivo, defina `VAULT_DEVICE` (padrão `/dev/hw_vault`).

## Comportamento

- **Handshake automático:** o driver encerra a sessão com a ESP a cada `open` e a cada `close`. Por isso `slot`, `set`, `get`, `rm` e `clear` fazem o handshake (`VAULT_IOC_HANDSHAKE`) antes da operação, no mesmo descritor. `status` não exige sessão e, pelo mesmo motivo, sempre mostra "autenticado: nao".
- **Slot no `set`:** `VAULT_IOC_WRITE_ENTRY` grava no slot ativo. Com o slot no comando, o `set` seleciona o slot antes de gravar. Sem ele, grava no slot ativo do driver, que continua entre um comando e outro (`vault_cli slot 5` e depois `vault_cli set email walancy` grava no 5).
- **`stats`:** só mostra o conteúdo de `/proc/hw_vault` (estado do driver e estatísticas). Não precisa de sessão nem da placa.
- **Validação antes de abrir:** slot fora de `0..15`, serviço ou usuário com 40 caracteres ou mais e `clear` sem confirmação são recusados antes de abrir o dispositivo.
- **Senha:** nunca vai por argumento (apareceria no `ps`). Em um terminal é lida sem eco; fora dele, vem da primeira linha do stdin. Aceita até 255 caracteres. O buffer da senha e o da credencial lida são zerados depois do uso, e nada é registrado em log.

## Erros

As mensagens saem em `stderr` com o `errno` traduzido e o texto de `strerror`:

| `errno` | Mensagem |
| :--- | :--- |
| `ENOENT` ao abrir, sem `/dev/hw_vault` | `/dev/hw_vault` não existe: o módulo está carregado? |
| `ENOENT`/`ENODEV` ao abrir, com `/dev/hw_vault` | porta serial da ESP não encontrada: a placa está conectada? |
| `EACCES` ao abrir, com `/dev/hw_vault` acessível | sem permissão na porta serial da ESP (grupo `dialout`) |
| `EBUSY` | dispositivo ocupado por outro processo |
| `ENODEV` | ESP ausente: a porta serial não está aberta |
| `ETIMEDOUT` | a ESP não respondeu a tempo |
| `EIO` | falha de comunicação com a ESP |
| `EBADMSG` | pacote corrompido (checksum inválido) |
| `EACCES` | autenticação recusada pela ESP (o segredo do firmware é diferente do parâmetro `secret=` do driver) |
| `ENOENT` em `get`/`rm` | slot vazio |
| `ENOSPC` | sem espaço no cofre |
| `EINVAL` | argumento inválido |
| `ENOTTY` | ioctl não suportado pelo driver (driver antigo ou outro dispositivo em `VAULT_DEVICE`) |

Códigos de saída: `0` sucesso, `1` falha na operação, `2` uso incorreto.
