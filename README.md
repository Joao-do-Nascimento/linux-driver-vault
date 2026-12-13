# Linux Driver Vault

> **Cofre de senhas em hardware:** uma ESP32 guarda as credenciais cifradas na memória não volátil, e um driver de caractere do kernel Linux conversa com ela pela USB serial. Um programa de linha de comando usa o driver para gravar, ler e apagar senhas.

O módulo `hw_vault.ko` cria o dispositivo `/dev/hw_vault`, usado com `open`, `read`, `write`, `ioctl` e `close`, e o arquivo `/proc/hw_vault`, com o estado, as estatísticas e uma configuração simples. A ESP32 autentica o host por desafio e resposta (HMAC-SHA256), guarda as credenciais com AES-256-GCM e mostra o estado num LED.

Projeto da disciplina de **Sistemas Operacionais** do Bacharelado em Ciências da Computação da **Universidade Tecnológica Federal do Paraná (UTFPR), Câmpus Campo Mourão**.

---

## Sumário

1. [Status do projeto](#status-do-projeto)
2. [Arquitetura](#arquitetura)
3. [Estrutura de diretórios](#estrutura-de-diretórios)
4. [Pré-requisitos](#pré-requisitos)
5. [Passo a passo, do zero à demonstração](#passo-a-passo-do-zero-à-demonstração)
6. [Referência de comandos](#referência-de-comandos)
7. [Passthrough USB da ESP32](#passthrough-usb-da-esp32)
8. [Solução de problemas](#solução-de-problemas)
9. [Documentação de cada parte](#documentação-de-cada-parte)

---

## Status do projeto

| Parte | Situação |
| :--- | :--- |
| Firmware: protocolo binário, handshake HMAC-SHA256, slots cifrados (AES-256-GCM) na NVS e LED de status | Pronto |
| Driver: `/dev/hw_vault` com `open`, `read`, `write`, `release` e leitura com timeout | Pronto |
| Driver: `ioctl` com os 7 comandos, handshake feito pelo próprio driver e logout da ESP ao abrir e ao fechar | Pronto |
| Driver: acesso exclusivo (`EBUSY`) e mutex em todas as operações | Pronto |
| Driver: `/proc/hw_vault` com estado, estatísticas e configuração (`reset`, `timeout_ms=`, `slot=`) | Pronto |
| App `vault_cli` com todos os comandos | Pronto |
| VM QEMU com kernel 6.18.65 e passthrough USB (CP2102 e CH340) | Pronto. Testado com as duas placas |
| Roteiro de testes automático com evidências (`tests/`) | Pronto |
| Revisão da limpeza e das mensagens de erro do driver | Pronto |

---

## Arquitetura

```text
 vault_cli (app/)          /dev/hw_vault e /proc/hw_vault        USB serial          ESP32 (firmware/)
 ┌──────────────┐  ioctl   ┌──────────────────────────────┐   pacotes de   ┌──────────────────────────┐
 │ set/get/rm/  │ ───────► │ hw_vault.ko (driver/)        │   346 bytes    │ parser + handshake HMAC  │
 │ status/stats │ ◄─────── │ handshake, mutex, timeout,   │ ─────────────► │ AES-256-GCM + NVS        │
 └──────────────┘          │ estatísticas                 │ ◄───────────── │ LED de status            │
                           └──────────────────────────────┘                └──────────────────────────┘
                                   common/: formato do pacote e comandos ioctl (usado pelos três)
```

- **Firmware (`firmware/`):** roda na ESP32. Recebe os pacotes, autentica a sessão, cifra e guarda as credenciais e responde. O projeto foi testado com duas placas: uma ESP32-D0WDQ6 com conversor USB-serial **CP2102** e uma ESP32 com conversor **CH340**, que é a usada na apresentação.
- **Protocolo compartilhado (`common/`):** o pacote binário de 346 bytes (`vault_protocol.h`) e os comandos `ioctl` (`vault_ioctl.h`), usados pelo firmware, pelo driver e pelo app.
- **Driver (`driver/`):** módulo do kernel **6.18.65**. Abre a serial da ESP, faz o handshake com a crypto API do kernel, serializa as operações com um mutex e expõe `/dev/hw_vault` e `/proc/hw_vault`.
- **App (`app/`):** o `vault_cli`, programa em C que usa o driver.
- **VM (`vm/`):** QEMU com o kernel 6.18.65, um sistema mínimo em BusyBox e a pasta do projeto compartilhada por 9p, para testar o driver sem arriscar o sistema do host.
- **Testes (`tests/`):** roteiro, testes automáticos e evidências.

---

## Estrutura de diretórios

```text
linux-driver-vault/
├── app/                      # Cliente de linha de comando
│   ├── vault_cli.c
│   └── Makefile
├── common/                   # Protocolo e ioctl compartilhados (+ README com o protocolo)
│   ├── vault_protocol.h
│   └── vault_ioctl.h
├── driver/                   # Módulo do kernel
│   ├── include/              # Headers do driver
│   ├── src/
│   │   ├── hw_vault.c        # init/exit do módulo e parâmetros
│   │   ├── file_operations.c # open, read, write, release
│   │   ├── ioctl_operations.c
│   │   ├── vault_monitor.c   # sessão, mutex e handshake
│   │   ├── monitor_helpers.c # serial, envio e recepção de pacotes
│   │   └── vault_proc.c      # /proc/hw_vault e estatísticas
│   ├── build/                # Saída da compilação (ignorada no git)
│   └── Makefile
├── firmware/                 # Firmware da ESP32 (PlatformIO)
│   ├── include/              # Headers (e o vault_secret.h, que não vai para o git)
│   ├── src/                  # main, serial_controller, vault_auth, vault_crypto, vault_storage, vault_led
│   └── platformio.ini
├── tests/                    # Roteiro de testes, testes automáticos e evidências
│   ├── run.sh
│   ├── vault_fulltest.c
│   ├── vault_readtest.c
│   └── evidencias/
├── vm/                       # VM de testes
│   ├── setup.sh              # Baixa e compila o kernel 6.18.65 e gera o initramfs
│   ├── build-rootfs.sh       # Empacota o initramfs.cpio.gz
│   └── run.sh                # Sobe a VM (com --usb, repassa a ESP32)
└── Makefile                  # Atalhos para tudo (veja "Referência de comandos")
```

---

## Pré-requisitos

### Host Linux (x86_64)

O driver, a VM e os testes são feitos para um host **Linux x86_64** (Debian, Ubuntu, Pop!\_OS). Instale:

```bash
sudo apt update
sudo apt install -y \
  build-essential flex bison bc libelf-dev libssl-dev \
  cpio busybox-static qemu-system-x86 wget xz-utils
```

Para gravar o firmware, instale o [PlatformIO](https://platformio.org/install/cli) (ou a extensão PlatformIO do VS Code) e coloque seu usuário no grupo `dialout`, para ter acesso à porta serial sem `sudo`:

```bash
sudo usermod -aG dialout $USER   # depois, saia da sessão e entre de novo
```

### Host Windows (só para gravar o firmware)

O driver não roda no Windows, mas dá para gravar o firmware por ele:

1. Instale o driver do conversor da sua placa:
   - **CP2102:** "CP210x Universal Windows Driver", em [silabs.com/developers/usb-to-uart-bridge-vcp-drivers](https://www.silabs.com/developers/usb-to-uart-bridge-vcp-drivers).
   - **CH340:** "CH341SER", em [wch-ic.com/downloads/CH341SER_EXE.html](https://www.wch-ic.com/downloads/CH341SER_EXE.html).
2. Conecte a placa e veja no **Gerenciador de Dispositivos**, em "Portas (COM e LPT)", qual porta ela recebeu (ex.: `COM3`).
3. Grave pelo PlatformIO, informando a porta se ele não achar sozinho: `pio run -d firmware -t upload --upload-port COM3`.

### Host Mac com Apple Silicon

Não há KVM nem x86 nativo. Use uma VM Linux (por exemplo, no [UTM](https://mac.getutm.app/)), repasse a placa para ela pelo menu USB do UTM e siga os passos de "Host Linux" lá dentro. A VM do projeto roda em modo emulado (TCG), mais lento, mas funciona.

---

## Passo a passo, do zero à demonstração

Os comandos marcados como **host** rodam no seu Linux, na raiz do projeto. Os marcados como **VM** rodam dentro da VM do projeto, depois do passo 5.

### 1. Clonar o projeto (host)

```bash
git clone https://github.com/Joao-do-Nascimento/linux-driver-vault.git
cd linux-driver-vault
```

### 2. Preparar o kernel e a VM (host, uma vez só)

```bash
cd vm
./setup.sh                  # baixa e compila o kernel 6.18.65 e gera o initramfs
./setup.sh --install-deps   # o mesmo, instalando antes as dependências pelo apt
./setup.sh --rebuild-kernel # força recompilar o kernel (ex.: depois de mudar a configuração)
cd ..
```

O kernel fica em `vm/linux-6.18.65/` e o sistema da VM em `vm/initramfs.cpio.gz`. A compilação do kernel demora de 10 a 30 minutos.

<details>
<summary>Setup manual (o que o <code>setup.sh</code> faz)</summary>

```bash
cd vm
wget https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.18.65.tar.xz
tar -xf linux-6.18.65.tar.xz
cd linux-6.18.65
make x86_64_defconfig
make kvm_guest.config
./scripts/config \
  --enable CONFIG_NET_9P --enable CONFIG_NET_9P_VIRTIO --enable CONFIG_9P_FS \
  --enable CONFIG_USB_SUPPORT --enable CONFIG_USB --enable CONFIG_USB_PCI \
  --enable CONFIG_USB_XHCI_HCD --enable CONFIG_USB_EHCI_HCD \
  --enable CONFIG_USB_SERIAL --enable CONFIG_USB_SERIAL_CH341 --enable CONFIG_USB_SERIAL_CP210X
make olddefconfig
make -j$(nproc)
cd ..
./build-rootfs.sh
```

O 9p compartilha a pasta do projeto com a VM. Os drivers `CH341` e `CP210X` são os dos conversores USB-serial das placas, e entram dentro do kernel (não como módulo), porque o sistema da VM não carrega módulos sozinho.
</details>

### 3. Gravar o firmware na ESP32 (host)

1. **Definir o segredo do handshake.** O firmware e o driver precisam usar o mesmo segredo:
   ```bash
   cp firmware/include/vault_secret.example.h firmware/include/vault_secret.h
   ```
   Troque o valor em `vault_secret.h`. Esse arquivo não vai para o git. Sem ele, o build usa o segredo de exemplo (`troque-este-segredo`) e mostra um aviso. **Os testes automáticos usam o segredo de exemplo.**
2. **Compilar e gravar**, com a placa conectada:
   ```bash
   make fw_build    # só compila
   make fw_upload   # compila e grava
   ```
3. **Conferir o LED:** depois de gravar, ele pisca devagar (1 s aceso, 1 s apagado), o que quer dizer "sem sessão".

A gravação apaga só o programa. As credenciais na memória da placa (NVS) continuam lá.

### 4. Compilar o driver, o app e os testes (host)

```bash
make driver_build   # gera driver/build/hw_vault.ko
make app_build      # gera app/vault_cli
make tests_build    # gera tests/vault_fulltest e tests/vault_readtest
```

Os binários do app e dos testes são estáticos, porque a VM não tem as bibliotecas do C. Todos compilam com `-Wall -Wextra`, e o driver também passa sem avisos com `make -C driver W=1`.

### 5. Subir a VM (host)

```bash
make driver_build_run_usb   # compila o driver e sobe a VM com a ESP32
make driver_build_run       # o mesmo, sem a placa
```

Espere aparecer `=== VM Kernel 6.18.65 pronta! Projeto em /mnt/driver-vault ===`. Dentro da VM, a pasta do projeto está em `/mnt/driver-vault`. O que você compilar no host aparece lá na hora.

Para sair da VM: **Ctrl+A** e depois **X**.

Conferir se a placa chegou na VM:

```sh
ls -l /dev/ttyUSB0
dmesg | grep -i ttyUSB      # ex.: "cp210x converter now attached to ttyUSB0"
```

### 6. Carregar o driver (VM)

```sh
dmesg -n 1                                         # tira as mensagens do kernel da tela
insmod /mnt/driver-vault/driver/build/hw_vault.ko
ls -l /dev/hw_vault
cat /proc/hw_vault
```

Com parâmetros (todos opcionais):

```sh
insmod /mnt/driver-vault/driver/build/hw_vault.ko port=/dev/ttyUSB0 timeout_ms=2000 secret=meu-segredo
```

| Parâmetro | Padrão | Para que serve |
| :--- | :--- | :--- |
| `port` | `/dev/ttyUSB0` | Porta serial da ESP32 |
| `timeout_ms` | `2000` | Quanto tempo esperar a resposta da ESP antes de desistir (`ETIMEDOUT`). Pode ser mudado depois em `/proc/hw_vault` |
| `secret` | `troque-este-segredo` | Segredo do handshake. Precisa ser igual ao do firmware. Só o root consegue ler o valor depois de carregado |

Para ver as mensagens do driver: `dmesg | grep "HW VAULT"`.

### 7. Usar o cofre com o `vault_cli` (VM)

```sh
cd /mnt/driver-vault/app

./vault_cli status                    # conexão, slot ativo e slots ocupados
./vault_cli set github walancy 3      # grava no slot 3; pede a senha sem mostrar na tela
./vault_cli get 3                     # mostra serviço, usuário e senha do slot 3
./vault_cli slot 5                    # escolhe o slot ativo
./vault_cli set email walancy         # grava no slot ativo (5)
./vault_cli rm 5                      # apaga o slot 5
./vault_cli handshake                 # só testa o login com a ESP
./vault_cli stats                     # mostra /proc/hw_vault
./vault_cli clear                     # apaga tudo (pede confirmação)
./vault_cli clear --yes               # apaga tudo sem perguntar (para scripts)
```

Exemplo de saída:

```text
$ ./vault_cli get 3
slot    : 3
servico : github
usuario : walancy
senha   : minha-senha

$ ./vault_cli status
conectado     : sim
autenticado   : nao
slot ativo    : 5
slots ocupados: 3 5 (2 de 16)
```

O "autenticado: não" é esperado: cada comando abre o dispositivo, faz o login, executa e fecha, e o driver encerra a sessão ao fechar.

Em scripts, a senha pode vir pelo stdin: `printf 'minha-senha\n' | ./vault_cli set github walancy 3`. Ela nunca vai como argumento, porque argumentos aparecem para qualquer usuário no `ps`.

Os slots vão de 0 a 15. O serviço e o usuário aceitam até 39 caracteres, e a senha até 255. Todos os comandos, mensagens de erro e códigos de saída estão em [`app/README.md`](app/README.md).

### 8. Consultar e configurar pelo `/proc/hw_vault` (VM)

```sh
cat /proc/hw_vault                     # estado e estatísticas
echo reset > /proc/hw_vault            # zera as estatísticas
echo timeout_ms=500 > /proc/hw_vault   # muda o timeout (1 a 60000 ms)
echo slot=4 > /proc/hw_vault           # muda o slot ativo (0 a 15)
```

Exemplo de saída:

```text
== estado
porta             : /dev/ttyUSB0 (ESP conectada)
baud              : 115200
timeout_ms        : 2000
em uso            : nao
autenticado       : nao
slot ativo        : 5
slots ocupados    : 3 5 (2 de 16)

== estatisticas
open              : 14 (falhas: 1)
read              : 0
write             : 0
ioctl             : 24
erros             : 3
timeouts          : 0
bytes enviados    : 21452
bytes recebidos   : 21543
pacotes enviados  : 62 (falhas: 0)
pacotes recebidos : 62 (falhas: 0)
ultima operacao   : ha 1 s
```

- **Quem pode escrever:** só o root. Na VM você já é root.
- **Valor inválido:** `slot=16`, `timeout_ms=0`, texto qualquer etc. dão `Invalid argument` e não mudam nada.
- **"slots ocupados":** mostra o último valor que o driver viu. Logo depois de carregar, aparece "desconhecido" até o primeiro `vault_cli status`.

### 9. Descarregar o driver (VM)

```sh
rmmod hw_vault
ls /dev/hw_vault /proc/hw_vault   # os dois devem ter sumido
```

### 10. Rodar os testes automáticos (VM)

```sh
sh /mnt/driver-vault/tests/run.sh
```

**Atenção: o teste apaga o cofre da placa.** Ele carrega e descarrega o driver sozinho, testa o módulo, a leitura com uma ESP falsa, o driver com a placa, o app, o `/proc` e a ESP desconectada. No fim, mostra um resumo (`OK` ou `FALHA` por seção) e grava os logs em `tests/evidencias/<data>/`. Sem a placa, as partes que precisam dela são puladas.

O roteiro com cada caso, o resultado esperado e o obtido está em [`tests/README.md`](tests/README.md).

### Roteiro curto para a demonstração

Com a VM aberta e a placa conectada:

```sh
dmesg -n 1
insmod /mnt/driver-vault/driver/build/hw_vault.ko
cd /mnt/driver-vault/app
./vault_cli status                  # cofre vazio
./vault_cli set github walancy 3    # digita a senha; o LED pisca rápido durante a gravação
./vault_cli get 3                   # a senha volta
./vault_cli get 4                   # "slot vazio"; o LED dá 3 piscadas de erro
./vault_cli stats                   # contadores do driver
echo slot=99 > /proc/hw_vault       # valor inválido é recusado
./vault_cli clear --yes
rmmod hw_vault
```

---

## Referência de comandos

### `make` (raiz do projeto)

| Comando | O que faz |
| :--- | :--- |
| `make build` | Compila driver, app e firmware |
| `make clean` | Apaga o que foi compilado do driver, do app e dos testes |
| `make driver_build` / `make driver_clean` | Compila ou apaga o módulo (`driver/build/hw_vault.ko`) |
| `make driver_build_run` | Compila o módulo e sobe a VM |
| `make driver_build_run_usb` | Compila o módulo e sobe a VM com a ESP32 |
| `make app_build` / `make app_clean` | Compila ou apaga o `app/vault_cli` |
| `make tests_build` / `make tests_clean` | Compila ou apaga os testes (precisa de Linux x86_64) |
| `make fw_build` / `make fw_upload` | Compila ou grava o firmware (precisa do PlatformIO) |

### Scripts da VM (`vm/`)

| Comando | O que faz |
| :--- | :--- |
| `./setup.sh [--install-deps] [--rebuild-kernel]` | Prepara o kernel 6.18.65 e o initramfs |
| `./build-rootfs.sh` | Refaz só o `initramfs.cpio.gz` |
| `./run.sh` | Sobe a VM |
| `./run.sh --usb` | Sobe a VM com a ESP32 (veja a próxima seção) |
| `VAULT_USB_IDS="vvvv:pppp" ./run.sh --usb` | Sobe a VM repassando outro conversor USB |

### Dentro da VM

| Comando | O que faz |
| :--- | :--- |
| `insmod .../hw_vault.ko [port=] [timeout_ms=] [secret=]` | Carrega o driver |
| `rmmod hw_vault` | Descarrega o driver |
| `lsmod` | Lista os módulos carregados |
| `dmesg \| grep "HW VAULT"` | Mensagens do driver |
| `dmesg -n 1` | Tira as mensagens do kernel do console |
| `cat /proc/hw_vault` | Estado e estatísticas do driver |
| `echo <comando> > /proc/hw_vault` | `reset`, `timeout_ms=<n>` ou `slot=<n>` |
| `/mnt/driver-vault/app/vault_cli <comando>` | Usa o cofre (veja o passo 7) |
| `sh /mnt/driver-vault/tests/run.sh` | Roda os testes |
| **Ctrl+A** e depois **X** | Sai da VM |

---

## Passthrough USB da ESP32

O `run.sh --usb` repassa a placa do host para a VM. Por padrão ele procura os dois conversores usados nas placas da equipe; o que não estiver conectado só fica aguardando:

| Conversor | ID USB | Driver no kernel da VM |
| :--- | :--- | :--- |
| CP2102 (Silicon Labs) | `10c4:ea60` | `CONFIG_USB_SERIAL_CP210X` |
| CH340 (WCH) | `1a86:7523` | `CONFIG_USB_SERIAL_CH341` |

Para descobrir o conversor da sua placa, rode `lsusb` no host com ela conectada. Para outra placa, passe o ID:

```bash
VAULT_USB_IDS="10c4:ea60" ./vm/run.sh --usb
```

Sem `/dev/kvm` (host ARM ou VM dentro de outra VM), o `run.sh` usa emulação (TCG): ele avisa no terminal, e a VM fica mais lenta, mas funciona.

Placas testadas no kernel 6.18.65, com o `tests/run.sh` completo (todas as seções OK):

- ESP32-D0WDQ6 com CP2102 (`10c4:ea60`), placa do Walancy;
- ESP32 com CH340 (`1a86:7523`), placa do João, usada na apresentação.

---

## Solução de problemas

| O que aparece | Causa provável | Como resolver |
| :--- | :--- | :--- |
| `vault_cli: /dev/hw_vault nao existe: o modulo hw_vault esta carregado?` | O driver não foi carregado | `insmod /mnt/driver-vault/driver/build/hw_vault.ko` |
| `vault_cli: porta serial da ESP nao encontrada: a placa esta conectada?` | A placa não chegou na VM | Suba com `make driver_build_run_usb`; confira `ls /dev/ttyUSB0`; veja "Passthrough USB" |
| `autenticacao recusada pela ESP` | O segredo do firmware é diferente do `secret=` do driver | Carregue o driver com o mesmo segredo do `vault_secret.h`, ou grave o firmware com o segredo de exemplo |
| `a ESP nao respondeu a tempo` | Firmware antigo ou não gravado, ou a placa está reiniciando | Grave o firmware atual (`make fw_upload`); espere 2 s depois de ligar a placa |
| `dispositivo ocupado por outro processo` | Outro programa está com `/dev/hw_vault` aberto | Feche o outro programa: só um usa o cofre por vez |
| `slot vazio` | O slot não tem credencial | `vault_cli status` mostra os slots ocupados |
| `insmod: ... File exists` | O driver já está carregado | `rmmod hw_vault` antes |
| `rmmod: ... in use` | Um programa ainda está com `/dev/hw_vault` aberto | Feche o programa e tente de novo |
| `echo ... > /proc/hw_vault: Invalid argument` | Comando ou valor fora da faixa | Veja o passo 8: `reset`, `timeout_ms=1..60000`, `slot=0..15` |
| A VM não pega a placa (`/dev/ttyUSB0` não aparece) | Sem permissão no USB do host, ou a placa está aberta em outro programa | Feche monitores seriais (`pio device monitor`, `screen`, Arduino IDE). Se faltar permissão, rode o `run.sh` com `sudo` ou crie a regra udev `SUBSYSTEM=="usb", ATTR{idVendor}=="10c4", ATTR{idProduct}=="ea60", MODE="0666"` em `/etc/udev/rules.d/99-esp-usb.rules` |
| `/dev/ttyUSB0` some do host enquanto a VM roda | O QEMU pegou a placa para a VM | É o esperado: ela volta ao host quando a VM fecha |
| `Permission denied` no `make fw_upload` | Usuário fora do grupo `dialout` | `sudo usermod -aG dialout $USER`, depois saia da sessão e entre de novo |
| Fora da VM, `Permission denied` ao abrir `/dev/hw_vault` | O driver abre a serial com as permissões de quem chamou | Rode como um usuário do grupo `dialout`. O `dmesg` mostra uma mensagem explicando isso |

---

## Documentação de cada parte

| Arquivo | Conteúdo |
| :--- | :--- |
| [`common/README.md`](common/README.md) | Protocolo: formato do pacote, checksum, comandos, códigos de resposta, handshake e `ioctl` |
| [`firmware/README.md`](firmware/README.md) | Firmware: compilação, segredo, módulos e padrões do LED |
| [`app/README.md`](app/README.md) | `vault_cli`: comandos, comportamento, erros e códigos de saída |
| [`tests/README.md`](tests/README.md) | Roteiro de testes com 27 casos e as evidências |

---

## Autores

- **João Augusto do Nascimento**
- **Walancy Heleonai Ferreira dos Santos**

Bacharelado em Ciências da Computação, UTFPR, Câmpus Campo Mourão.

---

## Licença

Este projeto é distribuído sob a licença **GPL-2.0**, em conformidade com os requisitos de licenciamento de módulos do kernel Linux.
