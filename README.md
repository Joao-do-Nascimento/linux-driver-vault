# Linux Driver Vault

> **Cofre de senhas em hardware (HSM / Vault físico):** Implementa um dispositivo físico externo (ESP32) que armazena e protege credenciais criptografadas em memória não volátil, comunicando-se com o driver de caractere do kernel Linux via interface serial USB.

> **Operações:** Estabelecer conexão e autenticar o dispositivo via handshake; Configurar o slot ativo de memória; Gravar e consultar credenciais (serviço, usuário e senha) com criptografia em hardware; Remover um slot específico ou limpar todo o cofre; Consultar o status da conexão, a ocupação dos slots e as métricas de transmissão do driver.

Driver de dispositivo Linux (_Kernel Module_) integrado a um cofre físico de senhas baseado em **ESP32**. O módulo expõe uma interface de caractere (`/dev/hw_vault`) e estatísticas via `/proc/hw_vault`, permitindo armazenar e recuperar credenciais em memória não volátil (NVS) do microcontrolador com sinalização física por hardware.

Projeto desenvolvido para a disciplina de **Sistemas Operacionais** do curso de Bacharelado em Ciências da Computação da **Universidade Tecnológica Federal do Paraná (UTFPR) — Câmpus Campo Mourão**.

---

## Arquitetura do Sistema

O projeto é dividido em quatro camadas principais:

- **Firmware (`firmware/`):** Executado no microcontrolador **ESP32-D0WD-V3** (com interface USB-Serial CH340).
- **Protocolo Compartilhado (`common/`):** Define as estruturas binárias empacotadas (`vault_entry` e `vault_packet`) e os comandos `ioctl` compartilhados entre o espaço do kernel e o espaço de usuário.
- **Driver de Kernel (`driver/`):** Módulo Linux (`hw_vault.ko`) desenvolvido seguindo as diretrizes do _The Linux Kernel Module Programming Guide (LKMPG)_ para o kernel **6.18.65**. Registra o character device `/dev/hw_vault`, o arquivo de status `/proc/hw_vault` e gerencia a comunicação serial/USB com a placa.
- **Aplicação User-Space (`app/`):** Cliente CLI em C que interage com `/dev/hw_vault` por meio de chamadas de sistema (`open`, `read`, `write`, `ioctl`, `close`).
- **Ambiente Virtualizado (`vm/`):** Ambiente de testes isolado com **QEMU/KVM**, kernel Linux **6.18.65** customizado, rootfs mínimo em **BusyBox** (`initramfs`) e compartilhamento de arquivos em tempo real via protocolo **9p (`virtfs`)**.

---

## Estrutura de Diretórios

```text
driver-vault/
├── app/                # Cliente CLI em user-space
├── common/             # Headers e definições de protocolo compartilhados
├── driver/             # Código-fonte e Makefile do módulo de kernel (.ko)
│   ├── src/            # Arquivos fonte (.c)
│   └── build/          # Artefatos de compilação gerados pelo kbuild (ignorado no Git)
├── firmware/           # Código-fonte do firmware da ESP32
├── tests/              # Roteiro de testes, testes automáticos e evidências
└── vm/                 # Scripts de inicialização da VM QEMU e rootfs mínimo
    ├── initramfs/      # Script /init do BusyBox
    ├── build-rootfs.sh # Empacotamento do initramfs.cpio.gz
    ├── run.sh          # Execução da VM com compartilhamento 9p e passthrough USB
    └── setup.sh        # Setup automatizado do kernel 6.18.65 e initramfs
```

---

## Pré-requisitos

No sistema host (Debian/Ubuntu/Pop!\_OS), instale as dependências de compilação do kernel, empacotamento do rootfs e virtualização:

```bash
sudo apt update
sudo apt install -y \
  build-essential flex bison bc libelf-dev libssl-dev \
  cpio busybox-static qemu-system-x86
```

---

## Configuração do Ambiente de Desenvolvimento (VM)

### Setup Automatizado (Recomendado)

Para baixar, configurar e compilar o kernel Linux **6.18.65** e gerar o `initramfs` automaticamente:

```bash
cd vm
./setup.sh                  # Usa as dependências já instaladas no host
./setup.sh --install-deps   # Instala as dependências via apt antes do setup
./setup.sh --rebuild-kernel # Força a reconfiguração e recompilação do kernel
```

### Setup Manual

1. **Baixar e extrair o kernel Linux 6.18.65 em `vm/`:**

   ```bash
   cd vm
   wget https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.18.65.tar.xz
   tar -xf linux-6.18.65.tar.xz
   ```

2. **Configurar e compilar o kernel (com suporte a 9p e aos conversores USB CH340 e CP2102):**

   ```bash
   cd linux-6.18.65
   make x86_64_defconfig
   make kvm_guest.config

   ./scripts/config \
     --enable CONFIG_NET_9P \
     --enable CONFIG_NET_9P_VIRTIO \
     --enable CONFIG_9P_FS \
     --enable CONFIG_USB_SUPPORT \
     --enable CONFIG_USB \
     --enable CONFIG_USB_PCI \
     --enable CONFIG_USB_XHCI_HCD \
     --enable CONFIG_USB_EHCI_HCD \
     --enable CONFIG_USB_SERIAL \
     --enable CONFIG_USB_SERIAL_CH341 \
     --enable CONFIG_USB_SERIAL_CP210X

   make olddefconfig
   make -j$(nproc)
   ```

3. **Gerar o `initramfs` mínimo com BusyBox:**

   ```bash
   cd ..
   chmod +x build-rootfs.sh run.sh
   ./build-rootfs.sh
   ```

---

## Compilação e Execução

### Alvos do `make` (raiz do projeto)

| Alvo | O que faz |
| :--- | :--- |
| `make build` | Compila driver, app e firmware de uma vez. |
| `make clean` | Remove os artefatos do driver e o binário do app. |
| `make driver_build` / `make driver_clean` | Compila ou limpa o módulo (`driver/build/hw_vault.ko`). |
| `make driver_build_run` | Compila o módulo e sobe a VM. |
| `make driver_build_run_usb` | Igual, com o passthrough USB da ESP32. |
| `make app_build` / `make app_clean` | Compila ou remove o cliente CLI (`app/vault_cli`, estático, para rodar na VM). |
| `make tests_build` / `make tests_clean` | Compila ou remove os testes automáticos (`tests/`, estáticos, para rodar na VM; precisa de um Linux x86_64). |
| `make fw_build` / `make fw_upload` | Compila ou grava o firmware da ESP32 (precisa do PlatformIO). |

### 1. Compilar o Módulo do Kernel

No host, dentro da pasta `driver/`:

```bash
cd driver
make
```

Os binários (`hw_vault.ko` e arquivos intermediários do kbuild) serão gerados isoladamente em `driver/build/`.

### 2. Iniciar a VM e Carregar o Driver

Inicie a máquina virtual (use `--usb` quando a ESP32 estiver conectada ao host):

```bash
cd vm
./run.sh             # Modo padrão (sem passthrough USB)
./run.sh --usb       # Modo com passthrough da ESP32
```

Sem `/dev/kvm` (host ARM, como Mac com Apple Silicon, ou uma VM dentro de outra), o `run.sh` usa emulação (TCG). Ele avisa no terminal; o boot continua rápido, só a execução fica mais lenta.

Dentro do shell da VM, a pasta raiz do projeto estará montada em `/mnt/driver-vault`:

```bash
insmod /mnt/driver-vault/driver/build/hw_vault.ko
dmesg | tail -n 5
```

Para descarregar o módulo:

```bash
rmmod hw_vault
dmesg | tail -n 5
```

_(Para encerrar a execução do QEMU no terminal, pressione `Ctrl+A` seguido de `X`)._

#### Passthrough USB da ESP32

O `run.sh --usb` repassa a placa do host para a VM. Por padrão ele procura os dois conversores usados nas placas da equipe; o que não estiver conectado só fica aguardando:

| Conversor | ID USB | Driver no kernel da VM |
| :--- | :--- | :--- |
| CP2102 (Silicon Labs) | `10c4:ea60` | `CONFIG_USB_SERIAL_CP210X` |
| CH340 (WCH) | `1a86:7523` | `CONFIG_USB_SERIAL_CH341` |

Os dois drivers são compilados dentro do kernel (não como módulo), porque o initramfs BusyBox não instala módulos. Para outra placa, passe o ID mostrado pelo `lsusb` no host:

```bash
VAULT_USB_IDS="10c4:ea60" ./run.sh --usb
```

Para conferir dentro da VM:

```bash
dmesg | grep -i ttyUSB     # ex.: "cp210x converter now attached to ttyUSB0"
ls -l /dev/ttyUSB0
```

Problemas comuns:

- **Permissão do USB no host:** o QEMU precisa de leitura e escrita no `/dev/bus/usb/...` da placa. Na sessão gráfica isso já costuma vir pela ACL do usuário; se não vier, rode o `run.sh` com `sudo` ou crie uma regra udev, por exemplo `SUBSYSTEM=="usb", ATTR{idVendor}=="10c4", ATTR{idProduct}=="ea60", MODE="0666"` em `/etc/udev/rules.d/99-esp-usb.rules`.
- **Driver do host:** o QEMU desconecta o `cp210x`/`ch341` do host ao pegar a placa, então o `/dev/ttyUSB0` some do host enquanto a VM roda e volta quando ela fecha.
- **Placa em uso:** feche monitores seriais (`pio device monitor`, `screen`, Arduino IDE) antes de subir a VM. A placa só pode ser usada por um lado de cada vez.
- **Host Mac com Apple Silicon:** rode dentro de uma VM Linux (ex.: UTM). Passe a placa do Mac para essa VM pelo menu USB e rode o `run.sh --usb` lá dentro.

Placas testadas: ESP32 com CP2102 (Walancy), no kernel 6.18.65 com o passthrough acima.

### 3. Rodar o Cliente CLI

Compile no host com `make app_build`. Com o módulo carregado, dentro da VM:

```bash
/mnt/driver-vault/app/vault_cli status
/mnt/driver-vault/app/vault_cli set github walancy 3   # pede a senha
/mnt/driver-vault/app/vault_cli get 3
```

Todos os comandos estão em [`app/README.md`](app/README.md).

### 4. Rodar os Testes

Compile no host com `make driver_build app_build tests_build`, suba a VM com `make driver_build_run_usb` e, dentro dela:

```bash
sh /mnt/driver-vault/tests/run.sh
```

Os logs ficam em `tests/evidencias/<data>/`. O roteiro com cada caso, o resultado esperado e o obtido está em [`tests/README.md`](tests/README.md).

---

## Autores

- **João Augusto do Nascimento**
- **João Guilherme Tsuchiya**
- **Walancy Heleonai Ferreira dos Santos**

Bacharelado em Ciências da Computação, UTFPR — Câmpus Campo Mourão.

---

## Licença

Este projeto é distribuído sob a licença **GPL-2.0**, em conformidade com os requisitos de licenciamento de módulos do kernel Linux.
