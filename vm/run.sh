#!/usr/bin/env bash
PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LINUX_VERSION="6.18.65"
BZIMAGE="$PROJECT_DIR/vm/linux-${LINUX_VERSION}/arch/x86/boot/bzImage"
INITRD="$PROJECT_DIR/vm/initramfs.cpio.gz"

# Com KVM a VM roda na velocidade do host. Sem ele (ex.: host ARM ou VM
# aninhada), o QEMU emula a CPU (TCG): mais lento, mas funciona.
if [[ -w /dev/kvm ]]; then
  ACCEL_ARGS="-enable-kvm -cpu host"
else
  echo "[run] /dev/kvm indisponivel: usando emulacao (TCG), o boot fica mais lento." >&2
  ACCEL_ARGS="-accel tcg -cpu max"
fi

# Passthrough da ESP32. Por padrao passa os dois conversores conhecidos,
# CH340 (1a86:7523) e CP2102 (10c4:ea60); o que nao estiver conectado so fica
# aguardando. Para outra placa: VAULT_USB_IDS="vvvv:pppp" ./run.sh --usb
# (aceita varios IDs separados por espaco; veja o ID com lsusb).
USB_IDS="${VAULT_USB_IDS:-1a86:7523 10c4:ea60}"
USB_ARGS=""
if [[ "${1:-}" == "--usb" ]]; then
  USB_ARGS="-device qemu-xhci,id=xhci"
  for id in $USB_IDS; do
    if [[ ! "$id" =~ ^[0-9a-fA-F]{4}:[0-9a-fA-F]{4}$ ]]; then
      echo "[run] ID USB invalido: '$id' (use vvvv:pppp)" >&2
      exit 1
    fi
    USB_ARGS+=" -device usb-host,bus=xhci.0,vendorid=0x${id%%:*},productid=0x${id##*:}"
  done
fi

exec qemu-system-x86_64 \
  $ACCEL_ARGS \
  -smp 4 \
  -m 512M \
  -kernel "$BZIMAGE" \
  -initrd "$INITRD" \
  -append "console=ttyS0 nokaslr quiet" \
  -virtfs local,path="$PROJECT_DIR",mount_tag=vault_share,security_model=mapped-xattr,id=hostshare \
  $USB_ARGS \
  -nographic
