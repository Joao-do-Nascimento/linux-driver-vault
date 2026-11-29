#!/usr/bin/env bash
PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LINUX_VERSION="6.18.65"
BZIMAGE="$PROJECT_DIR/vm/linux-${LINUX_VERSION}/arch/x86/boot/bzImage"
INITRD="$PROJECT_DIR/vm/initramfs.cpio.gz"

USB_ARGS=""
if [[ "$1" == "--usb" ]]; then
  USB_ARGS="-device qemu-xhci,id=xhci -device usb-host,vendorid=0x1a86,productid=0x7523"
fi

exec qemu-system-x86_64 \
  -enable-kvm \
  -cpu host \
  -smp 4 \
  -m 512M \
  -kernel "$BZIMAGE" \
  -initrd "$INITRD" \
  -append "console=ttyS0 nokaslr quiet" \
  -virtfs local,path="$PROJECT_DIR",mount_tag=vault_share,security_model=mapped-xattr,id=hostshare \
  $USB_ARGS \
  -nographic
