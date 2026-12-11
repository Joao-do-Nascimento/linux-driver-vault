#!/usr/bin/env bash
set -euo pipefail

VM_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LINUX_VERSION="6.18.65"
LINUX_MAJOR="${LINUX_VERSION%%.*}"
KERNEL_TARBALL="linux-${LINUX_VERSION}.tar.xz"
KERNEL_URL="https://cdn.kernel.org/pub/linux/kernel/v${LINUX_MAJOR}.x/${KERNEL_TARBALL}"
KERNEL_DIR="$VM_DIR/linux-${LINUX_VERSION}"
ROOTFS_DIR="$VM_DIR/initramfs"
TMP_TARBALL="$VM_DIR/${KERNEL_TARBALL}.tmp"

INSTALL_DEPS=false
REBUILD_KERNEL=false

usage() {
  cat <<EOF
Uso: $(basename "$0") [opções]

Configura o ambiente da VM QEMU com o kernel Linux ${LINUX_VERSION} e initramfs BusyBox.

Opções:
  --install-deps    Instala as dependências do host via apt antes do setup
  --rebuild-kernel  Força a reconfiguração e recompilação do kernel Linux ${LINUX_VERSION}
  -h, --help        Exibe esta ajuda
EOF
}

cleanup() {
  rm -f "$TMP_TARBALL"
}
trap cleanup EXIT

install_deps() {
  echo "[setup] Instalando dependências via apt..."
  sudo apt update
  sudo apt install -y \
    build-essential flex bison bc libelf-dev libssl-dev \
    cpio busybox-static qemu-system-x86 wget xz-utils
}

check_deps() {
  local missing=()

  for cmd in wget tar xz make gcc flex bison bc cpio qemu-system-x86_64; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
      missing+=("$cmd")
    fi
  done

  if [[ ! -x /bin/busybox ]]; then
    missing+=("/bin/busybox (pacote busybox-static)")
  fi

  if [[ ! -f /usr/include/gelf.h ]]; then
    missing+=("libelf-dev")
  fi

  if [[ ! -f /usr/include/openssl/ssl.h ]]; then
    missing+=("libssl-dev")
  fi

  if (( ${#missing[@]} > 0 )); then
    echo "[setup] Erro: dependências ausentes: ${missing[*]}" >&2
    echo "[setup] Execute './setup.sh --install-deps' (Debian/Ubuntu) ou instale os pré-requisitos manualmente." >&2
    exit 1
  fi
}

for arg in "$@"; do
  case "$arg" in
    --install-deps)
      INSTALL_DEPS=true
      ;;
    --rebuild-kernel)
      REBUILD_KERNEL=true
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "[setup] Opção desconhecida: $arg" >&2
      usage >&2
      exit 1
      ;;
  esac
done

if [[ "$INSTALL_DEPS" == true ]]; then
  install_deps
fi

check_deps

if [[ ! -d "$KERNEL_DIR" ]]; then
  if [[ ! -f "$VM_DIR/$KERNEL_TARBALL" ]]; then
    echo "[setup] Baixando Linux ${LINUX_VERSION}..."
    wget -O "$TMP_TARBALL" "$KERNEL_URL"
    mv "$TMP_TARBALL" "$VM_DIR/$KERNEL_TARBALL"
  else
    echo "[setup] Tarball encontrado em ${VM_DIR}/${KERNEL_TARBALL}, pulando download."
  fi

  echo "[setup] Extraindo ${KERNEL_TARBALL}..."
  tar -xf "$VM_DIR/$KERNEL_TARBALL" -C "$VM_DIR"
else
  echo "[setup] Código-fonte do kernel já existe em ${KERNEL_DIR}, pulando download e extração."
fi

if [[ "$REBUILD_KERNEL" == true || ! -f "$KERNEL_DIR/arch/x86/boot/bzImage" || ! -f "$KERNEL_DIR/Module.symvers" ]]; then
  echo "[setup] Configurando e compilando o kernel Linux ${LINUX_VERSION}..."
  (
    cd "$KERNEL_DIR"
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
    make -j"$(nproc)"
  )
else
  echo "[setup] Kernel já compilado (${KERNEL_DIR}/arch/x86/boot/bzImage). Use --rebuild-kernel para recompilar."
fi

echo "[setup] Gerando script ${ROOTFS_DIR}/init..."
mkdir -p "$ROOTFS_DIR"
cat <<EOF > "$ROOTFS_DIR/init"
#!/bin/sh
/bin/busybox --install -s /bin

mount -t proc none /proc
mount -t sysfs none /sys
mount -t devtmpfs none /dev

mkdir -p /mnt/driver-vault
mount -t 9p -o trans=virtio,version=9p2000.L vault_share /mnt/driver-vault
if [ -f /mnt/driver-vault/driver/build/hw_vault.ko ]; then
  echo "Para carregar o driver: insmod /mnt/driver-vault/driver/build/hw_vault.ko"
fi

echo "=== VM Kernel ${LINUX_VERSION} pronta! Projeto em /mnt/driver-vault ==="
exec setsid cttyhack /bin/sh
EOF

chmod +x "$VM_DIR/build-rootfs.sh" "$VM_DIR/run.sh"

echo "[setup] Gerando initramfs.cpio.gz..."
bash "$VM_DIR/build-rootfs.sh"

echo "[setup] Ambiente da VM (Linux ${LINUX_VERSION}) pronto!"
echo "[setup] Execute '${VM_DIR}/run.sh' (ou 'sudo ${VM_DIR}/run.sh --usb' com a ESP32 conectada)."
