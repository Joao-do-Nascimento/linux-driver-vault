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

2. **Configurar e compilar o kernel (com suporte a 9p e USB/CH340):**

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
     --module CONFIG_USB_SERIAL_CH341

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
sudo ./run.sh --usb  # Modo com passthrough da ESP32 ()
```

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

### 3. Rodar o Cliente CLI

Compile no host com `make app_build`. Com o módulo carregado, dentro da VM:

```bash
/mnt/driver-vault/app/vault_cli status
/mnt/driver-vault/app/vault_cli set github walancy 3   # pede a senha
/mnt/driver-vault/app/vault_cli get 3
```

Todos os comandos estão em [`app/README.md`](app/README.md).

---

## Autores

- **João Augusto do Nascimento**
- **João Guilherme Tsuchiya**
- **Walancy Heleonai Ferreira dos Santos**

Bacharelado em Ciências da Computação, UTFPR — Câmpus Campo Mourão.

---

## Licença

Este projeto é distribuído sob a licença **GPL-2.0**, em conformidade com os requisitos de licenciamento de módulos do kernel Linux.
