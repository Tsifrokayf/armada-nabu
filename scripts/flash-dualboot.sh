#!/usr/bin/env bash
set -euo pipefail

# ==============================================================================
# Armada OS Dual-Boot Installer & Maintenance Tool for Xiaomi Pad 5 (nabu)
# Supports: macOS & Linux
# Preserves: Android userdata (sda31) & vendor_boot_a (e.g. NabuSuper DTB)
#
# Usage:
#   ./flash-dualboot.sh [artifacts-dir]
#   DEVICE_SERIAL=753ae53f ./flash-dualboot.sh .
#   ./flash-dualboot.sh --update-kernel [armada-nabu.efi]
#   ./flash-dualboot.sh --restore <backup-dir>
#   ./flash-dualboot.sh --check
# ==============================================================================

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SERIAL="${DEVICE_SERIAL:-}"
BACKUP_DIR="${BACKUP_DIR:-$HOME/Downloads/nabu_armada_backup}"
SKIP_VERIFY=0
MODE="install"
ARG_PATH=""

usage() {
    cat <<'EOF'
Armada OS Dual-Boot Installer for Xiaomi Pad 5 (nabu)

Usage:
  ./flash-dualboot.sh [options] [artifacts-dir]
  ./flash-dualboot.sh --update-kernel [path/to/armada-nabu.efi]
  ./flash-dualboot.sh --restore <backup-dir>
  ./flash-dualboot.sh --check

Options:
  -s, --serial <ID>     Target ADB/fastboot device serial (or set DEVICE_SERIAL)
  -b, --backup <DIR>    Backup directory (default: ~/Downloads/nabu_armada_backup)
  --skip-verify         Skip SHA256SUMS.txt verification
  --update-kernel       Update only armada-nabu.efi on ESP (keeps rootfs & games)
  --restore <DIR>       Restore boot_a.img and esp.img from backup via fastboot
  --check               Check prerequisites, connected tablet, root & partitions only
  -h, --help            Show this help

Examples:
  ./flash-dualboot.sh .
  DEVICE_SERIAL=753ae53f ./flash-dualboot.sh ~/Downloads/armada-nabu-release
  ./flash-dualboot.sh --update-kernel ./armada-nabu.efi
  ./flash-dualboot.sh --restore ~/Downloads/nabu_armada_backup
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        -s|--serial)
            SERIAL="${2:?missing serial argument}"
            shift 2
            ;;
        -b|--backup)
            BACKUP_DIR="${2:?missing backup directory}"
            shift 2
            ;;
        --skip-verify)
            SKIP_VERIFY=1
            shift
            ;;
        --update-kernel)
            MODE="update-kernel"
            shift
            if [ $# -gt 0 ] && [[ "$1" != -* ]]; then
                ARG_PATH="$1"
                shift
            fi
            ;;
        --restore)
            MODE="restore"
            ARG_PATH="${2:?usage: flash-dualboot.sh --restore <backup-dir>}"
            shift 2
            ;;
        --check)
            MODE="check"
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        -*)
            echo "ERROR: unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
        *)
            ARG_PATH="$1"
            shift
            ;;
    esac
done

# Prefer bundled ./platform-tools next to the script if present, otherwise PATH
find_tool() {
    local name="$1"
    if [ -x "$SCRIPT_DIR/platform-tools/$name" ]; then
        echo "$SCRIPT_DIR/platform-tools/$name"
    elif command -v "$name" >/dev/null 2>&1; then
        command -v "$name"
    else
        return 1
    fi
}

ADB_BIN="$(find_tool adb || true)"
FB_BIN="$(find_tool fastboot || true)"
ZSTD_BIN="$(find_tool zstd || true)"

require_adb_fastboot() {
    local missing=()
    [ -n "$ADB_BIN" ] || missing+=(adb)
    [ -n "$FB_BIN" ] || missing+=(fastboot)
    if [ "${#missing[@]}" -gt 0 ]; then
        echo "ERROR: Missing required Android Platform Tools: ${missing[*]}" >&2
        echo "  macOS : brew install android-platform-tools zstd" >&2
        echo "  Ubuntu: sudo apt install adb fastboot zstd" >&2
        echo "  Fedora: sudo dnf install android-tools zstd" >&2
        echo "  Or extract Google platform-tools into: $SCRIPT_DIR/platform-tools/" >&2
        exit 1
    fi
}

resolve_adb_serial() {
    if [ -n "$SERIAL" ]; then
        ADB_CMD=("$ADB_BIN" -s "$SERIAL")
        FB_CMD=("$FB_BIN" -s "$SERIAL")
        return 0
    fi
    local devs=()
    while IFS= read -r line; do
        [ -n "$line" ] && devs+=("$line")
    done < <("$ADB_BIN" devices | awk 'NR>1 && $2=="device" {print $1}')
    if [ "${#devs[@]}" -eq 0 ]; then
        echo "ERROR: No Android device found over ADB." >&2
        echo "  1. Boot the tablet into Android / HyperOS." >&2
        echo "  2. Enable USB Debugging and authorize this computer." >&2
        exit 1
    elif [ "${#devs[@]}" -gt 1 ]; then
        echo "ERROR: Multiple ADB devices detected. Specify one with --serial <ID> or DEVICE_SERIAL=<ID>:" >&2
        printf '  - %s\n' "${devs[@]}" >&2
        exit 1
    fi
    SERIAL="${devs[0]}"
    ADB_CMD=("$ADB_BIN" -s "$SERIAL")
    FB_CMD=("$FB_BIN" -s "$SERIAL")
    echo "==> Auto-selected ADB device: $SERIAL"
}

resolve_fb_serial() {
    if [ -n "$SERIAL" ]; then
        FB_CMD=("$FB_BIN" -s "$SERIAL")
        return 0
    fi
    local devs=()
    while IFS= read -r line; do
        [ -n "$line" ] && devs+=("$line")
    done < <("$FB_BIN" devices | awk '$2=="fastboot" {print $1}')
    if [ "${#devs[@]}" -eq 0 ]; then
        echo "ERROR: No device found in fastboot mode." >&2
        exit 1
    elif [ "${#devs[@]}" -gt 1 ]; then
        echo "ERROR: Multiple fastboot devices detected. Specify one with --serial <ID>:" >&2
        printf '  - %s\n' "${devs[@]}" >&2
        exit 1
    fi
    SERIAL="${devs[0]}"
    FB_CMD=("$FB_BIN" -s "$SERIAL")
    echo "==> Auto-selected fastboot device: $SERIAL"
}

verify_checksums() {
    local dir="$1"
    local sums="$dir/SHA256SUMS.txt"
    if [ "$SKIP_VERIFY" -eq 1 ] || [ ! -f "$sums" ]; then
        return 0
    fi
    echo "==> Verifying SHA-256 checksums ($sums)..."
    local checker=""
    if command -v sha256sum >/dev/null 2>&1; then
        checker="sha256sum"
    elif command -v shasum >/dev/null 2>&1; then
        checker="shasum -a 256"
    else
        echo "    (sha256sum/shasum not found, skipping verification)"
        return 0
    fi
    local checked=0
    while read -r expected file; do
        [ -n "${expected:-}" ] || continue
        [[ "$expected" == \#* ]] && continue
        file="${file#\*}"
        if [ -f "$dir/$file" ]; then
            local actual
            actual="$( (cd "$dir" && $checker "$file") | awk '{print $1}' )"
            if [ "$actual" != "$expected" ]; then
                echo "ERROR: Checksum mismatch for $file!" >&2
                echo "  expected: $expected" >&2
                echo "  actual  : $actual" >&2
                echo "  Re-download this file before flashing." >&2
                exit 1
            fi
            echo "    OK: $file"
            checked=$((checked + 1))
        fi
    done < "$sums"
    [ "$checked" -gt 0 ] && echo "    Verified $checked release file(s)."
}

preflight_tablet() {
    echo "==> Running pre-flight safety checks on tablet ($SERIAL)..."
    "${ADB_CMD[@]}" get-state >/dev/null

    local uid
    uid="$("${ADB_CMD[@]}" shell "su -c 'id -u'" 2>/dev/null | tr -d '\r\n' || true)"
    if [ "$uid" != "0" ]; then
        echo "ERROR: Root (su) access is not available via ADB." >&2
        echo "  Grant shell root access in Magisk / KernelSU / APatch and try again." >&2
        exit 1
    fi

    local product
    product="$("${ADB_CMD[@]}" shell "getprop ro.product.device" 2>/dev/null | tr -d '\r\n' || true)"
    echo "    Device prop : ${product:-unknown} (serial $SERIAL)"
    if [ -n "$product" ] && [ "$product" != "nabu" ]; then
        echo "WARNING: ro.product.device is '$product' (expected 'nabu')." >&2
        read -r -p "Continue anyway? [y/N] " ans
        [[ "$ans" =~ ^[Yy]$ ]] || exit 1
    fi

    local part_info
    part_info="$("${ADB_CMD[@]}" shell "su -c '
        has_esp=0; has_linux=0; has_win=0; has_boot=0
        [ -b /dev/block/by-name/esp ] && has_esp=1
        [ -b /dev/block/by-name/linux ] && has_linux=1
        [ -b /dev/block/by-name/win ] && has_win=1
        [ -b /dev/block/by-name/boot_a ] && has_boot=1
        echo \"esp=\$has_esp linux=\$has_linux win=\$has_win boot_a=\$has_boot\"
    '" | tr -d '\r')"
    echo "    Partitions  : $part_info"

    if [[ "$part_info" != *"boot_a=1"* ]]; then
        echo "ERROR: /dev/block/by-name/boot_a not found!" >&2
        exit 1
    fi
    if [[ "$part_info" != *"esp=1"* ]] || { [[ "$part_info" != *"linux=1"* ]] && [[ "$part_info" != *"win=1"* ]]; }; then
        echo "" >&2
        echo "ERROR: Required Dual-Boot partitions ('esp' and 'linux' or 'win') were NOT found!" >&2
        echo "  Nothing on your tablet has been modified." >&2
        echo "  Before running this installer on a stock single-partition Xiaomi Pad 5," >&2
        echo "  create 'esp' (512 MB FAT32) and 'linux' (45-60 GB ext4) in TWRP/OrangeFox." >&2
        echo "  See step-by-step instructions in INSTALL_RU.md (Шаг 1, Сценарий B)." >&2
        exit 1
    fi
    echo "    Pre-flight PASSED (HyperOS/Android userdata sda31 will NOT be touched)."
}

# ---- Mode: restore ----
if [ "$MODE" = "restore" ]; then
    require_adb_fastboot
    BK="$ARG_PATH"
    [ -f "$BK/boot_a.img" ] || { echo "ERROR: missing $BK/boot_a.img" >&2; exit 1; }
    [ -f "$BK/esp.img" ] || { echo "ERROR: missing $BK/esp.img" >&2; exit 1; }
    resolve_fb_serial
    echo "==> Restoring boot_a and esp from $BK onto $SERIAL"
    "${FB_CMD[@]}" flash boot_a "$BK/boot_a.img"
    "${FB_CMD[@]}" flash esp "$BK/esp.img"
    echo "==> Restored! Rebooting into Android/HyperOS..."
    "${FB_CMD[@]}" reboot
    exit 0
fi

# ---- Mode: check ----
if [ "$MODE" = "check" ]; then
    require_adb_fastboot
    echo "adb      : $ADB_BIN"
    echo "fastboot : $FB_BIN"
    echo "zstd     : ${ZSTD_BIN:-MISSING}"
    resolve_adb_serial
    preflight_tablet
    exit 0
fi

# ---- Mode: update-kernel ----
if [ "$MODE" = "update-kernel" ]; then
    EFI_FILE="${ARG_PATH:-$SCRIPT_DIR/armada-nabu.efi}"
    [ -f "$EFI_FILE" ] || { echo "ERROR: missing UKI file: $EFI_FILE" >&2; exit 1; }
    require_adb_fastboot
    resolve_adb_serial
    preflight_tablet
    echo "==> Updating /EFI/armada/armada-nabu.efi on ESP (rootfs & games untouched)..."
    "${ADB_CMD[@]}" push "$EFI_FILE" /data/local/tmp/armada-nabu.efi
    "${ADB_CMD[@]}" shell "su -c '
set -e
mkdir -p /data/local/tmp/esp_upd
umount -lf /dev/block/by-name/esp 2>/dev/null || true
mount /dev/block/by-name/esp /data/local/tmp/esp_upd
mkdir -p /data/local/tmp/esp_upd/EFI/armada
cp -f /data/local/tmp/armada-nabu.efi /data/local/tmp/esp_upd/EFI/armada/armada-nabu.efi
sync
ls -lh /data/local/tmp/esp_upd/EFI/armada/armada-nabu.efi
umount /data/local/tmp/esp_upd
rm -rf /data/local/tmp/esp_upd /data/local/tmp/armada-nabu.efi
'"
    echo "==> UKI updated cleanly! Reboot and choose Armada OS in rEFInd."
    exit 0
fi

# ---- Mode: install (full Dual-Boot) ----
require_adb_fastboot
ART_DIR="${ARG_PATH:-$SCRIPT_DIR}"
ROOTFS="$ART_DIR/armada-nabu-rootfs.img"
EFI_TAR="$ART_DIR/armada-nabu-dualboot-efi.tar.gz"

verify_checksums "$ART_DIR"

if [ ! -f "$ROOTFS" ] && ls "$ART_DIR"/armada-nabu-rootfs.img.zst.part.* >/dev/null 2>&1; then
    if [ -z "$ZSTD_BIN" ]; then
        echo "ERROR: 'zstd' is required to decompress armada-nabu-rootfs.img.zst.part.*" >&2
        echo "  macOS : brew install zstd" >&2
        echo "  Ubuntu: sudo apt install zstd" >&2
        echo "  Fedora: sudo dnf install zstd" >&2
        exit 1
    fi
    echo "==> Reassembling & decompressing armada-nabu-rootfs.img (requires ~10 GB free disk)..."
    cat "$ART_DIR"/armada-nabu-rootfs.img.zst.part.* | "$ZSTD_BIN" -d -o "$ROOTFS"
elif [ ! -f "$ROOTFS" ] && [ -f "$ART_DIR/armada-nabu-rootfs.img.zst" ]; then
    [ -n "$ZSTD_BIN" ] || { echo "ERROR: 'zstd' is required to decompress $ART_DIR/armada-nabu-rootfs.img.zst" >&2; exit 1; }
    echo "==> Decompressing armada-nabu-rootfs.img.zst..."
    "$ZSTD_BIN" -d "$ART_DIR/armada-nabu-rootfs.img.zst" -o "$ROOTFS"
fi

[ -f "$ROOTFS" ] || { echo "ERROR: missing $ROOTFS (or armada-nabu-rootfs.img.zst.part.*)" >&2; exit 1; }
[ -f "$EFI_TAR" ] || { echo "ERROR: missing $EFI_TAR" >&2; exit 1; }

resolve_adb_serial
preflight_tablet

echo "==> [1/5] Backing up boot_a, esp & GPT table to $BACKUP_DIR"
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
"${ADB_CMD[@]}" pull /data/local/tmp/armada_inst/sda_gpt.bak "$BACKUP_DIR/sda_gpt.bak" 2>/dev/null || true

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

# Rename win -> linux (type 8300) without touching userdata (sda31)
if [ -b /dev/block/by-name/win ] && [ ! -b /dev/block/by-name/linux ]; then
  WIN_DEV="$(readlink -f /dev/block/by-name/win)"
  WIN_PART="${WIN_DEV#/dev/block/sda}"
  if [ -n "$WIN_PART" ]; then
    sgdisk --change-name="${WIN_PART}:linux" --typecode="${WIN_PART}:8300" /dev/block/sda
    partprobe /dev/block/sda 2>/dev/null || blockdev --rereadpt /dev/block/sda 2>/dev/null || true
  fi
fi

# Patch current boot_a (preserves HyperOS / custom Android kernel!) with DBKP UEFI chainloader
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
found_fb=0
for _ in $(seq 1 40); do
    if "$FB_BIN" devices | grep -q "$SERIAL"; then
        found_fb=1
        break
    fi
    sleep 1
done
if [ "$found_fb" -ne 1 ]; then
    echo "ERROR: Tablet ($SERIAL) did not appear in fastboot within 40s." >&2
    echo "  If it is in fastboot, flash manually:" >&2
    echo "    fastboot -s $SERIAL flash linux \"$ROOTFS\"" >&2
    echo "    fastboot -s $SERIAL flash boot_a \"$BACKUP_DIR/boot_a_dbkp.img\"" >&2
    echo "    fastboot -s $SERIAL reboot" >&2
    exit 1
fi

"${FB_CMD[@]}" flash linux "$ROOTFS"
"${FB_CMD[@]}" flash boot_a "$BACKUP_DIR/boot_a_dbkp.img"

echo "==> [5/5] Done! Rebooting into rEFInd Dual-Boot menu (Armada OS / HyperOS 3)!"
"${FB_CMD[@]}" reboot
