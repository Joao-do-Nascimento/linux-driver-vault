# Roteiro de testes

Testes do driver `hw_vault`, da comunicação com a ESP32 e do cliente `vault_cli` (issue #17). A maior parte roda sozinha dentro da VM do projeto. Os logs de cada rodada ficam em `evidencias/<data>/`.

## Arquivos

| Arquivo | O que faz |
| --- | --- |
| `run.sh` | Roda todos os testes dentro da VM e grava os logs em `evidencias/<data>/` |
| `vault_readtest.c` | Testa a leitura do driver (#3) com uma ESP falsa num pseudo-terminal (pty). Não precisa da placa |
| `vault_fulltest.c` | Testa o driver com a ESP de verdade: validações, handshake, gravar, ler, apagar, limpar e persistência depois de reiniciar a placa |
| `Makefile` | Compila os dois testes de forma estática, porque a VM só tem o BusyBox |

## Como rodar

Pré-requisitos:

- **Firmware:** gravado com o segredo de exemplo (`firmware/include/vault_secret.example.h` copiado para `vault_secret.h`).
- **Cofre vazio:** o `vault_fulltest` aborta se encontrar dados, para não apagar nada.
- **Compilação:** os testes usam `mount` e pty do Linux, então precisam ser compilados num Linux x86_64. Num Mac, compile num contêiner com `CC=x86_64-linux-gnu-gcc`.

No host:

```bash
make driver_build app_build tests_build
make driver_build_run_usb      # sobe a VM com a placa (passthrough USB)
```

Dentro da VM:

```sh
sh /mnt/driver-vault/tests/run.sh
```

O script carrega e descarrega o módulo sozinho. Ao final, ele mostra o resumo de cada seção e sai com `0` se nenhuma falhou. Sem a placa (`make driver_build_run`), a seção `04-esp` e as operações do app são puladas, e o resto roda normalmente.

O `vault_fulltest` reinicia a ESP pelo pino EN antes de começar. Com `VAULT_SKIP_RESET=1` ele pula esse reset, o que serve para conferir se quem usou a placa antes deixou a sessão fechada.

Cada linha de teste termina com um destes marcadores:

| Marcador | Significado |
| --- | --- |
| `[OK ]` | O caso passou |
| `[FALHA]` | O caso falhou |
| `[PEND]` | Falha já conhecida, que depende de uma issue aberta. Aparece no log, mas não reprova a rodada |

## Roteiro

Resultado obtido na rodada de 2026-12-12, com o kernel 6.18.65 na VM QEMU e a ESP32-D0WDQ6 com conversor CP2102 em passthrough. Os logs estão em [`evidencias/2026-12-12/`](evidencias/2026-12-12/).

| # | Caso | Passos | Esperado | Obtido | Evidência |
| --- | --- | --- | --- | --- | --- |
| 1 | Carregar e descarregar o módulo | `insmod` e `rmmod` 20 vezes seguidas | 20/20 sem erro; nada sobra em `/dev/hw_vault`, `/sys/class/hw_vault`, `/sys/module/hw_vault` e `/proc/hw_vault` | 20/20, nada sobrou | `02-modulo.log` |
| 2 | `open` duplo | Abrir `/dev/hw_vault` duas vezes | O segundo `open` falha com `EBUSY` | `EBUSY` | `04-esp.log` |
| 3 | Validação do `write` | Enviar pacote com tamanho, checksum, magic, slot (20) ou comando (9) inválido | O driver recusa com `EINVAL` sem mandar para a ESP | `EINVAL` nos 5 casos | `04-esp.log` |
| 4 | Operação sem login | `READ` e `SET_SLOT` antes do handshake | `ERR_AUTH` | `ERR_AUTH` | `04-esp.log` |
| 5 | Handshake incorreto | Resposta sem desafio pendente; HMAC errado; módulo carregado com `secret=` errado | `ERR_AUTH`; pelo app, "autenticação recusada" | Igual ao esperado | `04-esp.log`, `05-app.log` |
| 6 | Handshake correto | Pedir o desafio e responder com o HMAC-SHA256 do segredo | `OK` e sessão aberta | `OK` | `04-esp.log` |
| 7 | Gravar, ler e sobrescrever | `WRITE` nos slots 0, 5 e 9; `READ` do 5; novo `WRITE` no 5; campos no tamanho máximo (39/39/255) | O `READ` devolve exatamente o que foi gravado; a ocupação mostra 0, 5 e 9 | Igual ao esperado | `04-esp.log` |
| 8 | Remover | `DELETE` do slot 5, duas vezes; `READ` do 5 | A ocupação passa a 0 e 9; o segundo `DELETE` e o `READ` dão `ERR_EMPTY` | Igual ao esperado | `04-esp.log` |
| 9 | Slot fora do limite | `SET_SLOT 16` por pacote e por ioctl | O driver recusa com `EINVAL` | `EINVAL` | `04-esp.log` |
| 10 | Novo handshake derruba a sessão | Pedir um novo desafio com a sessão aberta e tentar `READ` | `ERR_AUTH` | `ERR_AUTH` | `04-esp.log` |
| 11 | Fechar e reabrir derruba a sessão | Autenticar mandando pacotes por `write`/`read`, fechar `/dev/hw_vault`, reabrir e tentar `READ` | `ERR_AUTH`: o driver manda o logout para a ESP ao abrir e ao fechar | `ERR_AUTH` | `04-esp.log` |
| 12 | Persistência depois de reiniciar a ESP | Gravar o slot 14, reiniciar a placa pelo pino EN (RTS), reabrir | A ocupação e o slot 14 continuam iguais; a sessão é zerada (`ERR_AUTH`) | Igual ao esperado | `04-esp.log` |
| 13 | Limpar | `CLEAR` e depois `READ` | A ocupação fica vazia; o `READ` dá `ERR_EMPTY` | Igual ao esperado | `04-esp.log` |
| 14 | Pacote com lixo, em pedaços ou corrompido | A ESP falsa manda lixo antes do magic, o pacote em pedaços de 50 bytes e um pacote com checksum errado | O lixo é descartado; o pacote é montado inteiro; o checksum errado dá `EBADMSG` e o pacote seguinte chega certo | Igual ao esperado | `03-leitura.log` |
| 15 | Leitura parcial | `read()` de 100 bytes, quatro vezes | 100 + 100 + 100 + 46 bytes, sem perder nada | Igual ao esperado | `03-leitura.log` |
| 16 | ESP muda (timeout) | A ESP falsa não responde (`timeout_ms=1000`); depois manda meio pacote e para | `ETIMEDOUT` em cerca de 1 s; o meio pacote é descartado e não se mistura com o próximo | `ETIMEDOUT` em 1,00 s; igual ao esperado | `03-leitura.log` |
| 17 | Resposta velha ao reabrir | A ESP falsa manda uma resposta que ninguém lê; fechar e reabrir | O driver descarta a resposta velha ao abrir | Descartou | `03-leitura.log` |
| 18 | Logout ao abrir | Abrir `/dev/hw_vault` e ver o que chega na ESP falsa | Um `HANDSHAKE` com payload zerado (encerra sessão antiga) | Igual ao esperado | `03-leitura.log` |
| 19 | Sinal durante a leitura | `SIGALRM` depois de 0,3 s com `timeout_ms=10000` | O `read()` volta com `EINTR` na hora | `EINTR` em 0,30 s | `03-leitura.log` |
| 20 | `O_NONBLOCK` | Ler sem dados; ler com meio pacote; ler depois do resto | `EAGAIN`, `EAGAIN` e o pacote inteiro | Igual ao esperado | `03-leitura.log` |
| 21 | ESP desconectada | Carregar o módulo com `port=` de uma porta que não existe e rodar `vault_cli status` | O app explica que a porta serial da ESP não foi encontrada | Igual ao esperado | `07-esp-ausente.log` |
| 22 | Validação de argumentos no app | `vault_cli get 99`, `slot 16`, comando desconhecido, `clear` fora de um terminal | Mensagem clara e código de saída 1 (ou 2 para comando desconhecido) | Igual ao esperado | `05-app.log` |
| 23 | Operações pelo app | `clear --yes`, `set` (senha pelo stdin), `get`, `get` de slot vazio, `slot 5` e depois `set` sem slot, `status`, `rm` duas vezes | Cada operação funciona; o `set` sem slot grava no slot escolhido no comando anterior; slot vazio dá "slot vazio" | Igual ao esperado | `05-app.log` |
| 24 | Cada `ioctl`, incluindo comando inválido e argumento inválido | Número inexistente, magic de outro driver, `READ_ENTRY` antes do `VAULT_IOC_HANDSHAKE`, ponteiro inválido, slot 16; depois os 7 comandos em sequência | `ENOTTY`, `ENOTTY`, `EACCES`, `EFAULT`, `EINVAL`; os 7 comandos funcionam e slot vazio dá `ENOENT` | Igual ao esperado | `04-esp.log` |
| 25 | Acesso concorrente | Um processo segura `/dev/hw_vault` aberto e outro roda `vault_cli status` | O segundo recebe "dispositivo ocupado" (`EBUSY`); as operações do driver passam por um mutex | Igual ao esperado | `05-app.log` |
| 26 | `/proc` e estatísticas | `cat /proc/hw_vault`; contar operações com a ESP ausente e com a placa; `echo reset`, `timeout_ms=500` e `slot=4`; valores inválidos (`slot=16`, `slot=-1`, `slot=abc`, `timeout_ms=0`, `timeout_ms=60001`, texto qualquer); `vault_cli stats`; `rmmod` | Mostra o estado e os contadores; os contadores sobem com as operações e o `reset` zera; valores válidos mudam o estado; os inválidos dão `EINVAL` e não mudam nada; o `rmmod` remove a entrada | Igual ao esperado | `06-proc.log`, `05-app.log` |
| 27 | Sem erro no kernel | Procurar `Oops`, `BUG:`, `WARNING:` e `Call Trace` no `dmesg` depois de tudo | Nenhuma ocorrência | 0 ocorrências | `08-dmesg.log`, `dmesg-completo.log` |

## Ao mudar o driver ou o firmware

1. Rode `run.sh` de novo, de preferência na placa da apresentação.
2. Se algum caso falhar por algo que ainda vai ser feito, marque-o como `[PEND]` (função `pending()` no `vault_fulltest.c`), citando a issue.
3. Atualize a coluna "Obtido" com a data da nova pasta em `evidencias/`.
