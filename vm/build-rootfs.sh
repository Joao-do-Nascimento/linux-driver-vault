set -e

VM_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOTFS_DIR="$VM_DIR/initramfs"

mkdir -p "$ROOTFS_DIR"/{bin,sbin,etc,proc,sys,dev,mnt,tmp}
cp /bin/busybox "$ROOTFS_DIR/bin/busybox"
chmod +x "$ROOTFS_DIR/bin/busybox"
ln -sf busybox "$ROOTFS_DIR/bin/sh"
chmod +x "$ROOTFS_DIR/init"

cd "$ROOTFS_DIR"
find . -print0 | cpio --null -ov --format=newc | gzip -9 > "$VM_DIR/initramfs.cpio.gz"
