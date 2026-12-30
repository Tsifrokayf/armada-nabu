#!/usr/bin/env bash
set -euo pipefail

# Safe Dual-Boot installer for Armada OS + HyperOS 3 on Xiaomi Pad 5 (nabu)
# Preserves Android userdata (sda31) AND vendor_boot_a (e.g. NabuSuper 692MHz DTB).
# Converts partition #32 (win) -> linux (ext4, 53.1 GiB) and installs rEFInd + DBKP.
#
# Usage:
#   DEVICE_SERIAL=753ae53f ./flash-dualboot.sh <release-artifacts-dir>
#   DEVICE_SERIAL=753ae53f ./flash-dualboot.sh --restore <backup-dir>

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SERIAL="${DEVICE_SERIAL:-}"
ADB_CMD=(adb)
FB_CMD=(fastboot)
if [ -n "$SERIAL" ]; then
    ADB_CMD=(adb -s "$SERIAL")
    FB_CMD=(fastboot -s "$SERIAL")
fi

if [ "${1:-}" = "--restore" ]; then
    BK="${2:?usage: flash-dualboot.sh --restore <backup-dir>}"
    echo "==> Restoring boot_a and esp from $BK"
    "${FB_CMD[@]}" flash boot_a "$BK/boot_a.img"
    "${FB_CMD[@]}" flash esp "$BK/esp.img"
    echo "==> Restored! Rebooting into Android..."
    "${FB_CMD[@]}" reboot
    exit 0
fi

ART_DIR="${1:-$SCRIPT_DIR}"
ROOTFS="$ART_DIR/armada-nabu-rootfs.img"
EFI_TAR="$ART_DIR/armada-nabu-dualboot-efi.tar.gz"
BACKUP_DIR="${BACKUP_DIR:-$HOME/Downloads/nabu_armada_backup}"

if [ ! -f "$ROOTFS" ] && ls "$ART_DIR"/armada-nabu-rootfs.img.zst.part.* >/dev/null 2>&1; then
    echo "==> Reassembling & decompressing armada-nabu-rootfs.img..."
    cat "$ART_DIR"/armada-nabu-rootfs.img.zst.part.* | zstd -d -o "$ROOTFS"
elif [ ! -f "$ROOTFS" ] && [ -f "$ART_DIR/armada-nabu-rootfs.img.zst" ]; then
    echo "==> Decompressing armada-nabu-rootfs.img.zst..."
    zstd -d "$ART_DIR/armada-nabu-rootfs.img.zst" -o "$ROOTFS"
fi

[ -f "$ROOTFS" ] || { echo "ERROR: missing $ROOTFS" >&2; exit 1; }
[ -f "$EFI_TAR" ] || { echo "ERROR: missing $EFI_TAR" >&2; exit 1; }

echo "==> [1/5] Verifying tablet in Android (ADB + root) & backing up boot/ESP"
"${ADB_CMD[@]}" get-state >/dev/null
mkdir -p "$BACKUP_DIR"
"${ADB_CMD[@]}" shell "su -c '
set -e
mkdir -p /data/local/tmp/armada_inst
chmod 777 /data/local/tmp/armada_inst
if [ ! -f /data/local/tmp/armada_inst/boot_a.orig.img ]; then
  dd if=/dev/block/by-name/boot_a of=/data/local/tmp/armada_inst/boot_a.orig.img bs=4M 2>/dev/null
fi
dd if=/dev/block/by-name/esp of=/data/local/tmp/armada_inst/esp.orig.img bs=4M 2>/dev/null
sgdisk --backup=/data/local/tmp/armada_inst/sda_gpt.bak /dev/block/sda 2>/dev/null || true
chmod 644 /data/local/tmp/armada_inst/*
'"
[ -f "$BACKUP_DIR/boot_a.img" ] || "${ADB_CMD[@]}" pull /data/local/tmp/armada_inst/boot_a.orig.img "$BACKUP_DIR/boot_a.img"
[ -f "$BACKUP_DIR/esp.img" ] || "${ADB_CMD[@]}" pull /data/local/tmp/armada_inst/esp.orig.img "$BACKUP_DIR/esp.img"

echo "==> [2/5] Pushing Dual-Boot EFI + DBKP bundle to tablet"
"${ADB_CMD[@]}" push "$EFI_TAR" /data/local/tmp/armada_inst/efi_dbkp.tar.gz

echo "==> [3/5] Installing rEFInd + armada-nabu.efi onto ESP, renaming win->linux, patching boot_a with DBKP"
"${ADB_CMD[@]}" shell "su -c 'sh -s'" <<'REMOTE_EOF'
set -e
cd /data/local/tmp/armada_inst
rm -rf unpacked esp_mnt
mkdir -p unpacked esp_mnt
tar -xzf efi_dbkp.tar.gz -C unpacked

# Mount ESP and stage rEFInd + armada-nabu.efi + AndroidBootPkg.efi
umount -lf /dev/block/by-name/esp 2>/dev/null || true
mount /dev/block/by-name/esp esp_mnt
rm -rf esp_mnt/EFI/BOOT esp_mnt/EFI/Boot esp_mnt/EFI/armada esp_mnt/EFI/android esp_mnt/EFI/Microsoft
mkdir -p esp_mnt/EFI
cp -rf unpacked/EFI/. esp_mnt/EFI/
sync
umount esp_mnt

# Rename partition 32 (win -> linux, type 8300) without touching userdata (sda31)
if [ -b /dev/block/by-name/win ] && [ ! -b /dev/block/by-name/linux ]; then
  sgdisk --change-name=32:linux --typecode=32:8300 /dev/block/sda
  partprobe /dev/block/sda 2>/dev/null || blockdev --rereadpt /dev/block/sda 2>/dev/null || true
fi

# Patch current boot_a (preserves NabuSuper Android kernel!) with DBKP UEFI chainloader
cd unpacked/DBKP
chmod 755 magiskboot DualBootKernelPatcher
cp /data/local/tmp/armada_inst/boot_a.orig.img boot.img
./magiskboot unpack -h boot.img
./DualBootKernelPatcher kernel SM8150_EFI.fd patchedKernel DualBoot.Sm8150.cfg ShellCode.NabuPStore.bin
FD_SIZE=$(stat -c %s SM8150_EFI.fd)
if ! tail -c "$FD_SIZE" patchedKernel | cmp -s - SM8150_EFI.fd; then
  set -- $(od -An -tu4 -j32 -N24 kernel)
  if [ "$#" -eq 6 ] && [ "$1:$2:$3:$4:$6" = "2680160256:0:$FD_SIZE:0:0" ] && [ "$5" -gt 0 ]; then
    head -c "$5" patchedKernel > kernel.new
    cat SM8150_EFI.fd >> kernel.new
    mv -f kernel.new patchedKernel
  fi
fi
mv -f patchedKernel kernel
./magiskboot repack boot.img
test -s new-boot.img
cp -f new-boot.img /data/local/tmp/armada_inst/boot_a_dbkp.img
chmod 644 /data/local/tmp/armada_inst/boot_a_dbkp.img
REMOTE_EOF

"${ADB_CMD[@]}" pull /data/local/tmp/armada_inst/boot_a_dbkp.img "$BACKUP_DIR/boot_a_dbkp.img"
"${ADB_CMD[@]}" shell "su -c 'rm -rf /data/local/tmp/armada_inst'"

echo "==> [4/5] Rebooting to fastboot and flashing Armada OS rootfs (linux) + DBKP boot_a"
"${ADB_CMD[@]}" reboot bootloader
for i in $(seq 1 30); do
    if fastboot devices | grep -q "${SERIAL:-fastboot}"; then
        break
    fi
    sleep 1
done

"${FB_CMD[@]}" flash linux "$ROOTFS"
"${FB_CMD[@]}" flash boot_a "$BACKUP_DIR/boot_a_dbkp.img"

echo "==> [5/5] Rebooting into rEFInd Dual-Boot menu (Armada OS / HyperOS 3)!"
"${FB_CMD[@]}" reboot
