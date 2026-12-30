#!/usr/bin/env bash
set -euo pipefail

# ==============================================================================
# Armada OS Multi-Boot Installer & Partition Tool for Xiaomi Pad 5 (nabu)
# Supports: macOS & Linux
# Compatible with ANY Android ROM (MIUI 12.5-14, HyperOS 1-3, LineageOS,
# crDroid, PixelOS, Evolution X, ArrowOS, stock & custom kernels, slots _a/_b),
# Dual-Boot (Android + Armada), Triple-Boot (Android + Windows + Armada),
# and Single-Boot (100% disk Armada OS).
#
# Usage:
#   ./flash-dualboot.sh [artifacts-dir]                  # Dual/Triple-Boot install
#   ./flash-dualboot.sh --partition                      # Interactive partition wizard (TWRP/OrangeFox)
#   ./flash-dualboot.sh --single-boot [artifacts-dir]    # Single-Boot (100% disk, no Android)
#   ./flash-dualboot.sh --update-kernel [armada-nabu.efi]# Fast UKI kernel update (keeps games)
#   ./flash-dualboot.sh --restore <backup-dir>           # Restore original Android boot + ESP
#   ./flash-dualboot.sh --check                          # Inspect device, slot, root & partitions
# ==============================================================================

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SERIAL="${DEVICE_SERIAL:-}"
BACKUP_DIR="${BACKUP_DIR:-$HOME/Downloads/nabu_armada_backup}"
SKIP_VERIFY=0
MODE="install"
ARG_PATH=""
RUN_AS_ROOT_PREFIX=""
ACTIVE_SLOT=""

usage() {
    cat <<'EOF'
Armada OS Multi-Boot Installer for Xiaomi Pad 5 (nabu)

Usage:
  ./flash-dualboot.sh [options] [artifacts-dir]
  ./flash-dualboot.sh --partition
  ./flash-dualboot.sh --single-boot [artifacts-dir]
  ./flash-dualboot.sh --update-kernel [path/to/armada-nabu.efi]
  ./flash-dualboot.sh --restore <backup-dir>
  ./flash-dualboot.sh --check

Options:
  -s, --serial <ID>     Target ADB/fastboot device serial (or set DEVICE_SERIAL)
  -b, --backup <DIR>    Backup directory (default: ~/Downloads/nabu_armada_backup)
  --skip-verify         Skip SHA256SUMS.txt verification
  --partition           Interactive disk partitioner in TWRP/OrangeFox (choose exact GB
                        for Armada OS / Windows / Android, or 100% Single-Boot; works on 128 & 256 GB)
  --single-boot         Install Armada OS only (flashes pure UEFI to boot_a/b, no Android)
  --update-kernel       Update only armada-nabu.efi on ESP (keeps rootfs & Steam games)
  --restore <DIR>       Restore original boot_a/b and esp from backup via fastboot
  --check               Check tools, connected tablet, active slot (_a/_b), root & partitions
  -h, --help            Show this help

Compatibility:
  Works with ANY Android ROM on Xiaomi Pad 5 (MIUI 12.5/13/14, HyperOS 1/2/3,
  LineageOS, crDroid, PixelOS, Evolution X, ArrowOS, custom kernels) on slot _a or _b,
  from rooted Android (Magisk/KernelSU/APatch) OR directly from TWRP/OrangeFox (no Android root needed!).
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
        --partition)
            MODE="partition"
            shift
            ;;
        --single-boot)
            MODE="single-boot"
            shift
            if [ $# -gt 0 ] && [[ "$1" != -* ]]; then
                ARG_PATH="$1"
                shift
            fi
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
    done < <("$ADB_BIN" devices | awk 'NR>1 && ($2=="device" || $2=="recovery") {print $1}')
    if [ "${#devs[@]}" -eq 0 ]; then
        echo "ERROR: No Xiaomi Pad 5 found over ADB (Android or Recovery)." >&2
        echo "  - In Android: enable USB Debugging and authorize this PC." >&2
        echo "  - In Recovery: boot TWRP / OrangeFox (fastboot boot twrp.img)." >&2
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

# Detect whether adb shell is ALREADY root (TWRP / OrangeFox / adb root) or requires `su -c`
detect_root_and_slot() {
    local direct_uid su_uid
    direct_uid="$("${ADB_CMD[@]}" shell "id -u" 2>/dev/null | tr -d '\r\n' || true)"
    if [ "$direct_uid" = "0" ]; then
        RUN_AS_ROOT_PREFIX=""
    else
        su_uid="$("${ADB_CMD[@]}" shell "su -c 'id -u'" 2>/dev/null | tr -d '\r\n' || true)"
        if [ "$su_uid" = "0" ]; then
            RUN_AS_ROOT_PREFIX="su"
        else
            echo "ERROR: Root access is not available over ADB." >&2
            echo "  Option A (Android): grant shell root access in Magisk / KernelSU / APatch." >&2
            echo "  Option B (No Android root needed): boot TWRP or OrangeFox via 'fastboot boot twrp.img' and re-run!" >&2
            exit 1
        fi
    fi

    ACTIVE_SLOT="$("${ADB_CMD[@]}" shell "getprop ro.boot.slot_suffix" 2>/dev/null | tr -d '\r\n' || true)"
    if [ "$ACTIVE_SLOT" != "_a" ] && [ "$ACTIVE_SLOT" != "_b" ]; then
        ACTIVE_SLOT="_a"
    fi
}

adb_root() {
    if [ -z "$RUN_AS_ROOT_PREFIX" ]; then
        "${ADB_CMD[@]}" shell "$1"
    else
        "${ADB_CMD[@]}" shell "su -c '$1'"
    fi
}

adb_root_stdin() {
    if [ -z "$RUN_AS_ROOT_PREFIX" ]; then
        "${ADB_CMD[@]}" shell "sh -s"
    else
        "${ADB_CMD[@]}" shell "su -c 'sh -s'"
    fi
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
    local require_parts="${1:-1}"
    echo "==> Running pre-flight safety checks on tablet ($SERIAL)..."
    detect_root_and_slot

    local adb_state product
    adb_state="$("${ADB_CMD[@]}" get-state 2>/dev/null | tr -d '\r\n' || true)"
    product="$("${ADB_CMD[@]}" shell "getprop ro.product.device" 2>/dev/null | tr -d '\r\n' || true)"
    [ -n "$product" ] || product="$("${ADB_CMD[@]}" shell "getprop ro.product.vendor.device" 2>/dev/null | tr -d '\r\n' || true)"
    echo "    ADB mode    : ${adb_state:-unknown} (root via: ${RUN_AS_ROOT_PREFIX:-direct uid 0})"
    echo "    Device prop : ${product:-unknown} (serial $SERIAL)"
    echo "    Active slot : ${ACTIVE_SLOT} (boot${ACTIVE_SLOT})"

    if [ -n "$product" ] && [ "$product" != "nabu" ]; then
        echo "WARNING: ro.product.device is '$product' (expected 'nabu')." >&2
        read -r -p "Continue anyway? [y/N] " ans
        [[ "$ans" =~ ^[Yy]$ ]] || exit 1
    fi

    local part_info
    part_info="$(adb_root "
        has_esp=0; has_linux=0; has_win=0; has_boot=0; linux_gb=0
        [ -b /dev/block/by-name/esp ] && has_esp=1
        [ -b /dev/block/by-name/linux ] && has_linux=1
        [ -b /dev/block/by-name/win ] && has_win=1
        [ -b /dev/block/by-name/boot${ACTIVE_SLOT} ] && has_boot=1
        if [ \$has_linux -eq 1 ]; then
            linux_gb=\$(( \$(blockdev --getsize64 /dev/block/by-name/linux 2>/dev/null || echo 0) / 1000000000 ))
        elif [ \$has_win -eq 1 ]; then
            linux_gb=\$(( \$(blockdev --getsize64 /dev/block/by-name/win 2>/dev/null || echo 0) / 1000000000 ))
        fi
        echo \"esp=\$has_esp linux=\$has_linux win=\$has_win boot${ACTIVE_SLOT}=\$has_boot target_gb=\${linux_gb}GB\"
    " | tr -d '\r')"
    echo "    Partitions  : $part_info"

    if [[ "$part_info" != *"boot${ACTIVE_SLOT}=1"* ]]; then
        echo "ERROR: /dev/block/by-name/boot${ACTIVE_SLOT} not found!" >&2
        exit 1
    fi

    if [ "$require_parts" -eq 1 ]; then
        if [[ "$part_info" != *"esp=1"* ]] || { [[ "$part_info" != *"linux=1"* ]] && [[ "$part_info" != *"win=1"* ]]; }; then
            echo "" >&2
            echo "ERROR: Required partitions ('esp' and 'linux' or 'win') were NOT found!" >&2
            echo "  Nothing on your tablet has been modified." >&2
            echo "" >&2
            echo "  To create partitions with YOUR chosen size (Dual-Boot, Triple-Boot, or 100% Single-Boot):" >&2
            echo "    1. Boot TWRP / OrangeFox (fastboot boot twrp.img)" >&2
            echo "    2. Run: ./flash-dualboot.sh --partition" >&2
            echo "  Or see INSTALL_RU.md (Шаг 1) for Hybrid TWRP 'partition' & manual steps." >&2
            exit 1
        fi
    fi
    echo "    Pre-flight PASSED."
}

decompress_rootfs_if_needed() {
    local art_dir="$1"
    ROOTFS="$art_dir/armada-nabu-rootfs.img"
    if [ ! -f "$ROOTFS" ] && ls "$art_dir"/armada-nabu-rootfs.img.zst.part.* >/dev/null 2>&1; then
        if [ -z "$ZSTD_BIN" ]; then
            echo "ERROR: 'zstd' is required to decompress armada-nabu-rootfs.img.zst.part.*" >&2
            echo "  macOS : brew install zstd" >&2
            echo "  Ubuntu: sudo apt install zstd" >&2
            echo "  Fedora: sudo dnf install zstd" >&2
            exit 1
        fi
        echo "==> Reassembling & decompressing armada-nabu-rootfs.img (requires ~10 GB free disk)..."
        cat "$art_dir"/armada-nabu-rootfs.img.zst.part.* | "$ZSTD_BIN" -d -o "$ROOTFS"
    elif [ ! -f "$ROOTFS" ] && [ -f "$art_dir/armada-nabu-rootfs.img.zst" ]; then
        [ -n "$ZSTD_BIN" ] || { echo "ERROR: 'zstd' is required to decompress $art_dir/armada-nabu-rootfs.img.zst" >&2; exit 1; }
        echo "==> Decompressing armada-nabu-rootfs.img.zst..."
        "$ZSTD_BIN" -d "$art_dir/armada-nabu-rootfs.img.zst" -o "$ROOTFS"
    fi
    [ -f "$ROOTFS" ] || { echo "ERROR: missing $ROOTFS (or armada-nabu-rootfs.img.zst.part.*)" >&2; exit 1; }
}

wait_for_fastboot() {
    local found_fb=0
    for _ in $(seq 1 45); do
        if "$FB_BIN" devices | grep -q "$SERIAL"; then
            found_fb=1
            break
        fi
        sleep 1
    done
    if [ "$found_fb" -ne 1 ]; then
        echo "ERROR: Tablet ($SERIAL) did not appear in fastboot within 45s." >&2
        exit 1
    fi
}

check_fastboot_part_fits() {
    local part="$1" img="$2" hex part_bytes img_bytes
    hex="$("${FB_CMD[@]}" getvar "partition-size:$part" 2>&1 \
        | sed -n "s/.*partition-size:$part:[[:space:]]*0x\([0-9a-fA-F]*\).*/\1/p" | head -n1)"
    [ -n "$hex" ] || return 0
    part_bytes=$((16#$hex))
    img_bytes="$(wc -c < "$img" | tr -d '[:space:]')"
    echo "    Fastboot check: partition '$part' = $((part_bytes / 1073741824)) GiB, image = $((img_bytes / 1073741824)) GiB"
    # Note: Android sparse image expands slightly above file size (~11.16 GiB unsparsed)
    if [ "$part_bytes" -lt 12500000000 ]; then
        echo "ERROR: Partition '$part' ($((part_bytes / 1000000000)) GB) is too small for Armada OS (needs >= 13 GB; 25+ GB recommended)." >&2
        echo "  Resize with './flash-dualboot.sh --partition' in TWRP/OrangeFox." >&2
        exit 1
    fi
}

# ==============================================================================
# MODE: --partition (Interactive partition size wizard in TWRP / OrangeFox)
# ==============================================================================
if [ "$MODE" = "partition" ]; then
    require_adb_fastboot
    resolve_adb_serial
    detect_root_and_slot

    adb_state="$("${ADB_CMD[@]}" get-state 2>/dev/null | tr -d '\r\n' || true)"
    has_zygote="$("${ADB_CMD[@]}" shell "ps -A 2>/dev/null || ps" | grep -c '[z]ygote' || true)"
    if [ "$adb_state" != "recovery" ] && [ "${has_zygote:-0}" -gt 0 ]; then
        echo "ERROR: --partition MUST be run while the tablet is booted into TWRP or OrangeFox Recovery!" >&2
        echo "  Android is currently running (userdata is mounted). Boot recovery first:" >&2
        echo "    adb reboot bootloader" >&2
        echo "    fastboot boot <twrp-or-orangefox-nabu.img>" >&2
        echo "  Then re-run: ./flash-dualboot.sh --partition" >&2
        exit 1
    fi

    echo "==> Inspecting UFS disk geometry on Xiaomi Pad 5 ($SERIAL)..."
    geom="$(adb_root '
        command -v parted >/dev/null 2>&1 || { echo "ERR=no_parted"; exit 0; }
        command -v sgdisk >/dev/null 2>&1 || { echo "ERR=no_sgdisk"; exit 0; }
        disk=/dev/block/sda
        max_mb=$(( $(blockdev --getsize64 "$disk") / 1000000 ))
        p30_end=$(parted -m "$disk" unit MB print 2>/dev/null | awk -F: '\''$1=="30"{gsub(/MB/,"",$3); printf "%d", ($3 + 0.5)}'\'')
        echo "MAX_MB=$max_mb P30_END=$p30_end"
    ' | tr -d '\r')"

    if [[ "$geom" == *"ERR=no_parted"* ]] || [[ "$geom" == *"ERR=no_sgdisk"* ]]; then
        echo "ERROR: Recovery is missing 'parted' or 'sgdisk'. Use Hybrid TWRP or OrangeFox for nabu." >&2
        exit 1
    fi

    MAX_MB="$(echo "$geom" | sed -n 's/.*MAX_MB=\([0-9]*\).*/\1/p')"
    P30_END="$(echo "$geom" | sed -n 's/.*P30_END=\([0-9]*\).*/\1/p')"
    if [ -z "$MAX_MB" ] || [ -z "$P30_END" ] || [ "$P30_END" -lt 9500 ] || [ "$P30_END" -gt 13000 ]; then
        echo "ERROR: Unexpected sda partition geometry (MAX_MB=${MAX_MB:-?}, P30_END=${P30_END:-?}). Refusing to touch GPT!" >&2
        exit 1
    fi

    ESP_START="$P30_END"
    ESP_SIZE_MB=512
    ESP_END=$((ESP_START + ESP_SIZE_MB))
    TOTAL_FREE_MB=$((MAX_MB - ESP_END))
    ANDROID_MIN_MB=10000
    MAX_DUAL_GB=$(( (TOTAL_FREE_MB - ANDROID_MIN_MB) / 1000 ))
    SINGLE_GB=$(( TOTAL_FREE_MB / 1000 ))

    echo ""
    echo "=============================================================="
    echo "  Разметка накопителя Xiaomi Pad 5 (общий объём: $((MAX_MB / 1000)) ГБ)"
    echo "  Системные разделы Android (sda1..sda30 до ${P30_END} МБ) НЕ затрагиваются."
    echo "=============================================================="
    echo "  [1] Dual-Boot   : Android + Armada OS  (выбор размера Armada: 25..${MAX_DUAL_GB} ГБ)"
    echo "  [2] Triple-Boot : Android + Windows + Armada OS (выбор размера для обеих ОС)"
    echo "  [3] Single-Boot : Только Armada OS на весь диск (~${SINGLE_GB} ГБ, без Android)"
    echo ""
    read -r -p "Выберите схему разметки [1-3]: " layout_choice

    WIN_MB=0
    LINUX_MB=0
    KEEP_ANDROID=1

    case "$layout_choice" in
        1)
            read -r -p "Сколько ГБ выделить под Armada OS (min 25, max ${MAX_DUAL_GB}, реком. $((MAX_DUAL_GB / 2))): " linux_gb
            [[ "$linux_gb" =~ ^[0-9]+$ ]] || { echo "ERROR: введите целое число ГБ." >&2; exit 1; }
            if [ "$linux_gb" -lt 25 ] || [ "$linux_gb" -gt "$MAX_DUAL_GB" ]; then
                echo "ERROR: размер Armada OS должен быть от 25 до ${MAX_DUAL_GB} ГБ." >&2
                exit 1
            fi
            LINUX_MB=$((linux_gb * 1000))
            ;;
        2)
            read -r -p "Сколько ГБ выделить под Windows (min 30, max $((MAX_DUAL_GB - 25))): " win_gb
            [[ "$win_gb" =~ ^[0-9]+$ ]] || { echo "ERROR: введите целое число ГБ." >&2; exit 1; }
            max_linux_after_win=$(( (TOTAL_FREE_MB - ANDROID_MIN_MB - win_gb * 1000) / 1000 ))
            if [ "$win_gb" -lt 30 ] || [ "$max_linux_after_win" -lt 25 ]; then
                echo "ERROR: недостаточно места (Windows >= 30 ГБ, Armada >= 25 ГБ, Android >= 10 ГБ)." >&2
                exit 1
            fi
            read -r -p "Сколько ГБ выделить под Armada OS (min 25, max ${max_linux_after_win}): " linux_gb
            [[ "$linux_gb" =~ ^[0-9]+$ ]] || { echo "ERROR: введите целое число ГБ." >&2; exit 1; }
            if [ "$linux_gb" -lt 25 ] || [ "$linux_gb" -gt "$max_linux_after_win" ]; then
                echo "ERROR: размер Armada OS должен быть от 25 до ${max_linux_after_win} ГБ." >&2
                exit 1
            fi
            WIN_MB=$((win_gb * 1000))
            LINUX_MB=$((linux_gb * 1000))
            ;;
        3)
            KEEP_ANDROID=0
            LINUX_MB="$TOTAL_FREE_MB"
            ;;
        *)
            echo "Отменено."
            exit 0
            ;;
    esac

    WIN_END=$((ESP_END + WIN_MB))
    LINUX_END=$((WIN_END + LINUX_MB))
    ANDROID_GB=$(( (MAX_MB - LINUX_END) / 1000 ))

    echo ""
    echo "=== Итоговая таблица разделов ==="
    echo "  ESP (sda31)       : ${ESP_SIZE_MB} МБ (FAT32, ESPNABU)"
    [ "$WIN_MB" -gt 0 ] && echo "  Windows (win)     : $((WIN_MB / 1000)) ГБ (NTFS, WINNABU)"
    echo "  Armada OS (linux) : $((LINUX_MB / 1000)) ГБ (ext4)"
    if [ "$KEEP_ANDROID" -eq 1 ]; then
        echo "  Android (userdata): ${ANDROID_GB} ГБ (f2fs/ext4)"
    else
        echo "  Android (userdata): НЕТ (Single-Boot: 100% диска отдано Armada OS)"
    fi
    echo ""
    echo "ВНИМАНИЕ: Разделы после sda30 (включая текущие пользовательские данные Android userdata)"
    echo "будут пересозданы и ОТФОРМАТИРОВАНЫ! Системные разделы прошивки (sda1..sda30) не трогаются."
    read -r -p "Введите YES для подтверждения: " confirm_part
    [ "$confirm_part" = "YES" ] || { echo "Отменено. Ничего не изменено."; exit 0; }

    echo "==> Сохраняем резервную копию текущей GPT-таблицы в $BACKUP_DIR..."
    mkdir -p "$BACKUP_DIR"
    adb_root "sgdisk --backup=/tmp/sda_gpt_pre_partition.bak /dev/block/sda"
    "${ADB_CMD[@]}" pull /tmp/sda_gpt_pre_partition.bak "$BACKUP_DIR/sda_gpt_pre_partition.bak"

    echo "==> Применяем новую разметку и форматируем разделы..."
    adb_root_stdin <<REMOTE_PART
set -e
disk=/dev/block/sda
umount -lf /data /sdcard /cache /metadata /dev/block/by-name/userdata /dev/block/by-name/esp /dev/block/by-name/linux /dev/block/by-name/win 2>/dev/null || true

# Remove any partitions >= 31 (never touches sda1..sda30!)
for p in 38 37 36 35 34 33 32 31; do
    parted -s "\$disk" rm "\$p" 2>/dev/null || true
done

sgdisk --resize-table 64 "\$disk"
parted -s "\$disk" mkpart esp fat32 ${ESP_START}MB ${ESP_END}MB
parted -s "\$disk" set 31 esp on
next_p=32
if [ ${WIN_MB} -gt 0 ]; then
    parted -s "\$disk" mkpart win ntfs ${ESP_END}MB ${WIN_END}MB
    win_p=\$next_p; next_p=\$((next_p + 1))
fi
if [ ${KEEP_ANDROID} -eq 1 ]; then
    parted -s "\$disk" mkpart linux ext4 ${WIN_END}MB ${LINUX_END}MB
    linux_p=\$next_p; next_p=\$((next_p + 1))
    parted -s "\$disk" mkpart userdata ext4 ${LINUX_END}MB 100%
    data_p=\$next_p
else
    parted -s "\$disk" mkpart linux ext4 ${WIN_END}MB 100%
    linux_p=\$next_p
fi
sync
partprobe "\$disk" 2>/dev/null || blockdev --rereadpt "\$disk" 2>/dev/null || true
sleep 2

echo "--> Форматирование esp (FAT32)..."
if command -v mkfs.fat >/dev/null 2>&1; then
    mkfs.fat -F32 -s1 "\${disk}31" -n ESPNABU
elif command -v mkfs.vfat >/dev/null 2>&1; then
    mkfs.vfat -F 32 -n ESPNABU "\${disk}31"
fi

if [ ${WIN_MB} -gt 0 ] && command -v mkfs.ntfs >/dev/null 2>&1; then
    echo "--> Форматирование win (NTFS)..."
    mkfs.ntfs -f "\${disk}\${win_p}" -L WINNABU
fi

echo "--> Форматирование linux (ext4)..."
mke2fs -t ext4 -F -L linux "\${disk}\${linux_p}"

if [ ${KEEP_ANDROID} -eq 1 ]; then
    echo "--> Форматирование userdata и metadata для Android..."
    if command -v make_f2fs >/dev/null 2>&1; then
        make_f2fs -f -g android "\${disk}\${data_p}" || mke2fs -t ext4 -F "\${disk}\${data_p}"
    else
        mke2fs -t ext4 -F "\${disk}\${data_p}"
    fi
    if [ -b /dev/block/by-name/metadata ]; then
        mke2fs -t ext4 -F /dev/block/by-name/metadata >/dev/null 2>&1 || true
    fi
fi

# Refresh GPT / fix backup header if recovery provides fixgpt
command -v fixgpt >/dev/null 2>&1 && fixgpt || sgdisk -e "\$disk" 2>/dev/null || true
parted -s "\$disk" unit GB print | tail -n 10
REMOTE_PART

    echo ""
    echo "==> Разметка завершена успешно!"
    if [ "$KEEP_ANDROID" -eq 1 ]; then
        echo "  Следующий шаг: перезагрузите Recovery (Reboot -> Recovery) и запустите:"
        echo "    ./flash-dualboot.sh ."
        echo "  (После установки первый запуск Android автоматически инициализирует чистую userdata.)"
    else
        echo "  Следующий шаг (Single-Boot — только Armada OS): перезагрузите Recovery и запустите:"
        echo "    ./flash-dualboot.sh --single-boot ."
    fi
    exit 0
fi

# ==============================================================================
# MODE: --restore
# ==============================================================================
if [ "$MODE" = "restore" ]; then
    require_adb_fastboot
    BK="$ARG_PATH"
    [ -f "$BK/esp.img" ] || { echo "ERROR: missing $BK/esp.img" >&2; exit 1; }
    resolve_fb_serial
    restored_boot=0
    for slot in _a _b; do
        if [ -f "$BK/boot${slot}.img" ]; then
            echo "==> Restoring boot${slot} from $BK/boot${slot}.img"
            "${FB_CMD[@]}" flash "boot${slot}" "$BK/boot${slot}.img"
            restored_boot=1
        fi
    done
    [ "$restored_boot" -eq 1 ] || { echo "ERROR: no boot_a.img or boot_b.img found in $BK" >&2; exit 1; }
    echo "==> Restoring esp from $BK/esp.img"
    "${FB_CMD[@]}" flash esp "$BK/esp.img"
    echo "==> Restored! Rebooting into Android..."
    "${FB_CMD[@]}" reboot
    exit 0
fi

# ==============================================================================
# MODE: --check
# ==============================================================================
if [ "$MODE" = "check" ]; then
    require_adb_fastboot
    echo "adb      : $ADB_BIN"
    echo "fastboot : $FB_BIN"
    echo "zstd     : ${ZSTD_BIN:-MISSING}"
    resolve_adb_serial
    preflight_tablet 0
    exit 0
fi

# ==============================================================================
# MODE: --update-kernel
# ==============================================================================
if [ "$MODE" = "update-kernel" ]; then
    EFI_FILE="${ARG_PATH:-$SCRIPT_DIR/armada-nabu.efi}"
    [ -f "$EFI_FILE" ] || { echo "ERROR: missing UKI file: $EFI_FILE" >&2; exit 1; }
    require_adb_fastboot
    resolve_adb_serial
    preflight_tablet 1
    echo "==> Updating /EFI/armada/armada-nabu.efi on ESP (rootfs & games untouched)..."
    "${ADB_CMD[@]}" push "$EFI_FILE" /data/local/tmp/armada-nabu.efi 2>/dev/null || "${ADB_CMD[@]}" push "$EFI_FILE" /tmp/armada-nabu.efi
    adb_root_stdin <<'REMOTE_UPD'
set -e
SRC=/data/local/tmp/armada-nabu.efi
[ -f "$SRC" ] || SRC=/tmp/armada-nabu.efi
MNT=/tmp/esp_upd
mkdir -p "$MNT"
umount -lf /dev/block/by-name/esp 2>/dev/null || true
mount /dev/block/by-name/esp "$MNT"
mkdir -p "$MNT/EFI/armada"
cp -f "$SRC" "$MNT/EFI/armada/armada-nabu.efi"
sync
ls -lh "$MNT/EFI/armada/armada-nabu.efi"
umount "$MNT"
rm -rf "$MNT" "$SRC"
REMOTE_UPD
    echo "==> UKI updated cleanly! Reboot and choose Armada OS in rEFInd."
    exit 0
fi

# ==============================================================================
# MODE: --single-boot (100% disk Armada OS only, pure UEFI on boot_a & boot_b)
# ==============================================================================
if [ "$MODE" = "single-boot" ]; then
    require_adb_fastboot
    ART_DIR="${ARG_PATH:-$SCRIPT_DIR}"
    EFI_TAR="$ART_DIR/armada-nabu-dualboot-efi.tar.gz"
    verify_checksums "$ART_DIR"
    decompress_rootfs_if_needed "$ART_DIR"
    [ -f "$EFI_TAR" ] || { echo "ERROR: missing $EFI_TAR" >&2; exit 1; }

    resolve_adb_serial
    preflight_tablet 1

    echo ""
    echo "WARNING: Single-Boot mode replaces Android boot_a & boot_b with pure UEFI!"
    echo "         Use standard mode (without --single-boot) if you want Dual-Boot with Android."
    read -r -p "Type YES to install Single-Boot Armada OS: " ans
    [ "$ans" = "YES" ] || { echo "Aborted."; exit 0; }

    mkdir -p "$BACKUP_DIR"
    STAGE_DIR="/tmp/armada_inst"
    adb_root "mkdir -p $STAGE_DIR && dd if=/dev/block/by-name/boot${ACTIVE_SLOT} of=$STAGE_DIR/boot${ACTIVE_SLOT}.orig.img bs=4M 2>/dev/null && dd if=/dev/block/by-name/esp of=$STAGE_DIR/esp.orig.img bs=4M 2>/dev/null && chmod 644 $STAGE_DIR/*"
    [ -f "$BACKUP_DIR/boot${ACTIVE_SLOT}.img" ] || "${ADB_CMD[@]}" pull "$STAGE_DIR/boot${ACTIVE_SLOT}.orig.img" "$BACKUP_DIR/boot${ACTIVE_SLOT}.img"
    [ -f "$BACKUP_DIR/esp.img" ] || "${ADB_CMD[@]}" pull "$STAGE_DIR/esp.orig.img" "$BACKUP_DIR/esp.img"

    "${ADB_CMD[@]}" push "$EFI_TAR" "$STAGE_DIR/efi_dbkp.tar.gz"
    adb_root_stdin <<'REMOTE_SB'
set -e
cd /tmp/armada_inst
rm -rf unpacked esp_mnt
mkdir -p unpacked esp_mnt
tar -xzf efi_dbkp.tar.gz -C unpacked
umount -lf /dev/block/by-name/esp 2>/dev/null || true
mount /dev/block/by-name/esp esp_mnt
rm -rf esp_mnt/EFI/BOOT esp_mnt/EFI/Boot esp_mnt/EFI/armada esp_mnt/EFI/android
mkdir -p esp_mnt/EFI
cp -rf unpacked/EFI/. esp_mnt/EFI/
sync
umount esp_mnt
cp -f unpacked/DBKP/uefi.img /tmp/armada_inst/uefi.img
chmod 644 /tmp/armada_inst/uefi.img
REMOTE_SB
    "${ADB_CMD[@]}" pull "$STAGE_DIR/uefi.img" "$BACKUP_DIR/uefi.img"
    adb_root "rm -rf $STAGE_DIR"

    echo "==> Rebooting to fastboot and flashing Armada OS (linux) + pure UEFI (boot_a/boot_b)..."
    "${ADB_CMD[@]}" reboot bootloader
    wait_for_fastboot
    check_fastboot_part_fits linux "$ROOTFS"
    "${FB_CMD[@]}" flash linux "$ROOTFS"
    "${FB_CMD[@]}" flash boot_a "$BACKUP_DIR/uefi.img"
    "${FB_CMD[@]}" flash boot_b "$BACKUP_DIR/uefi.img"
    echo "==> Single-Boot Armada OS installed! Rebooting..."
    "${FB_CMD[@]}" reboot
    exit 0
fi

# ==============================================================================
# MODE: install (Universal Dual-Boot / Triple-Boot with ANY Android ROM)
# ==============================================================================
require_adb_fastboot
ART_DIR="${ARG_PATH:-$SCRIPT_DIR}"
EFI_TAR="$ART_DIR/armada-nabu-dualboot-efi.tar.gz"

verify_checksums "$ART_DIR"
decompress_rootfs_if_needed "$ART_DIR"
[ -f "$EFI_TAR" ] || { echo "ERROR: missing $EFI_TAR" >&2; exit 1; }

resolve_adb_serial
preflight_tablet 1

# Use /tmp/armada_inst in Recovery (always writable) or /data/local/tmp/armada_inst in Android
STAGE_DIR="/data/local/tmp/armada_inst"
if [ -z "$RUN_AS_ROOT_PREFIX" ]; then
    STAGE_DIR="/tmp/armada_inst"
fi

echo "==> [1/5] Backing up boot${ACTIVE_SLOT}, vendor_boot${ACTIVE_SLOT}, esp & GPT to $BACKUP_DIR"
mkdir -p "$BACKUP_DIR"
adb_root "
set -e
mkdir -p $STAGE_DIR
chmod 777 $STAGE_DIR
if [ ! -f $STAGE_DIR/boot${ACTIVE_SLOT}.orig.img ]; then
  dd if=/dev/block/by-name/boot${ACTIVE_SLOT} of=$STAGE_DIR/boot${ACTIVE_SLOT}.orig.img bs=4M 2>/dev/null
fi
if [ -b /dev/block/by-name/vendor_boot${ACTIVE_SLOT} ] && [ ! -f $STAGE_DIR/vendor_boot${ACTIVE_SLOT}.orig.img ]; then
  dd if=/dev/block/by-name/vendor_boot${ACTIVE_SLOT} of=$STAGE_DIR/vendor_boot${ACTIVE_SLOT}.orig.img bs=4M 2>/dev/null || true
fi
dd if=/dev/block/by-name/esp of=$STAGE_DIR/esp.orig.img bs=4M 2>/dev/null
sgdisk --backup=$STAGE_DIR/sda_gpt.bak /dev/block/sda 2>/dev/null || true
chmod 644 $STAGE_DIR/*
"
[ -f "$BACKUP_DIR/boot${ACTIVE_SLOT}.img" ] || "${ADB_CMD[@]}" pull "$STAGE_DIR/boot${ACTIVE_SLOT}.orig.img" "$BACKUP_DIR/boot${ACTIVE_SLOT}.img"
[ -f "$BACKUP_DIR/vendor_boot${ACTIVE_SLOT}.img" ] || "${ADB_CMD[@]}" pull "$STAGE_DIR/vendor_boot${ACTIVE_SLOT}.orig.img" "$BACKUP_DIR/vendor_boot${ACTIVE_SLOT}.img" 2>/dev/null || true
[ -f "$BACKUP_DIR/esp.img" ] || "${ADB_CMD[@]}" pull "$STAGE_DIR/esp.orig.img" "$BACKUP_DIR/esp.img"
"${ADB_CMD[@]}" pull "$STAGE_DIR/sda_gpt.bak" "$BACKUP_DIR/sda_gpt.bak" 2>/dev/null || true

echo "==> [2/5] Pushing Dual-Boot EFI + DBKP bundle to tablet"
"${ADB_CMD[@]}" push "$EFI_TAR" "$STAGE_DIR/efi_dbkp.tar.gz"

echo "==> [3/5] Installing rEFInd + armada-nabu.efi onto ESP (preserving Windows if present) & patching boot${ACTIVE_SLOT} with DBKP"
adb_root_stdin <<REMOTE_EOF
set -e
STAGE_DIR="$STAGE_DIR"
ACTIVE_SLOT="$ACTIVE_SLOT"
cd "\$STAGE_DIR"
rm -rf unpacked esp_mnt
mkdir -p unpacked esp_mnt
tar -xzf efi_dbkp.tar.gz -C unpacked

# Mount ESP and stage rEFInd + armada-nabu.efi + AndroidBootPkg.efi
# Preserve EFI/Microsoft if Windows is installed (automatic Triple-Boot!)
umount -lf /dev/block/by-name/esp 2>/dev/null || true
mount /dev/block/by-name/esp esp_mnt
HAS_WIN_EFI=0
[ -f esp_mnt/EFI/Microsoft/Boot/bootmgfw.efi ] && HAS_WIN_EFI=1
rm -rf esp_mnt/EFI/BOOT esp_mnt/EFI/Boot esp_mnt/EFI/armada esp_mnt/EFI/android
mkdir -p esp_mnt/EFI
cp -rf unpacked/EFI/. esp_mnt/EFI/
if [ "\$HAS_WIN_EFI" -eq 1 ]; then
  cat >> esp_mnt/EFI/BOOT/refind.conf <<'WIN_ENTRY'

menuentry "Windows" {
    icon /EFI/BOOT/themes/refind-theme-regular/icons/512-192/os_win8.png
    loader /EFI/Microsoft/Boot/bootmgfw.efi
}
WIN_ENTRY
fi
sync
umount esp_mnt

# If ONLY 'win' exists (no 'linux'), rename win -> linux (type 8300) without touching userdata.
# If both 'win' and 'linux' exist (Triple-Boot), keep both intact!
if [ -b /dev/block/by-name/win ] && [ ! -b /dev/block/by-name/linux ]; then
  WIN_DEV="\$(readlink -f /dev/block/by-name/win)"
  WIN_PART="\${WIN_DEV#/dev/block/sda}"
  if [ -n "\$WIN_PART" ]; then
    sgdisk --change-name="\${WIN_PART}:linux" --typecode="\${WIN_PART}:8300" /dev/block/sda
    partprobe /dev/block/sda 2>/dev/null || blockdev --rereadpt /dev/block/sda 2>/dev/null || true
  fi
fi

# Verify boot\${ACTIVE_SLOT} contains a real Android kernel (not a raw UEFI image) before DBKP patching
cd unpacked/DBKP
chmod 755 magiskboot DualBootKernelPatcher
cp "\$STAGE_DIR/boot\${ACTIVE_SLOT}.orig.img" boot.img
KSZ="\$(./magiskboot verify boot.img 2>&1 | grep KERNEL_SZ | awk -F'[][]' '{print \$2}' || true)"
if [ -n "\$KSZ" ] && [ "\$KSZ" -lt 5000000 ]; then
  echo "ERROR: boot\${ACTIVE_SLOT} already contains a raw UEFI image (KERNEL_SZ=\$KSZ), not an Android kernel!" >&2
  echo "  Flash your ROM's stock boot.img to boot\${ACTIVE_SLOT} first, or use --single-boot." >&2
  exit 1
fi

# Patch active boot\${ACTIVE_SLOT} (works with MIUI, HyperOS, LineageOS, crDroid, PixelOS, AOSP & custom kernels)
./magiskboot unpack -h boot.img
./DualBootKernelPatcher kernel SM8150_EFI.fd patchedKernel DualBoot.Sm8150.cfg ShellCode.NabuPStore.bin
FD_SIZE=\$(stat -c %s SM8150_EFI.fd)
if ! tail -c "\$FD_SIZE" patchedKernel | cmp -s - SM8150_EFI.fd; then
  set -- \$(od -An -tu4 -j32 -N24 kernel)
  if [ "\$#" -eq 6 ] && [ "\$1:\$2:\$3:\$4:\$6" = "2680160256:0:\$FD_SIZE:0:0" ] && [ "\$5" -gt 0 ]; then
    head -c "\$5" patchedKernel > kernel.new
    cat SM8150_EFI.fd >> kernel.new
    mv -f kernel.new patchedKernel
  fi
fi
mv -f patchedKernel kernel
./magiskboot repack boot.img
test -s new-boot.img
cp -f new-boot.img "\$STAGE_DIR/boot\${ACTIVE_SLOT}_dbkp.img"
chmod 644 "\$STAGE_DIR/boot\${ACTIVE_SLOT}_dbkp.img"
REMOTE_EOF

"${ADB_CMD[@]}" pull "$STAGE_DIR/boot${ACTIVE_SLOT}_dbkp.img" "$BACKUP_DIR/boot${ACTIVE_SLOT}_dbkp.img"
adb_root "rm -rf $STAGE_DIR"

echo "==> [4/5] Rebooting to fastboot and flashing Armada OS rootfs (linux) + DBKP (boot${ACTIVE_SLOT})"
"${ADB_CMD[@]}" reboot bootloader
wait_for_fastboot
check_fastboot_part_fits linux "$ROOTFS"

"${FB_CMD[@]}" flash linux "$ROOTFS"
"${FB_CMD[@]}" flash "boot${ACTIVE_SLOT}" "$BACKUP_DIR/boot${ACTIVE_SLOT}_dbkp.img"

echo "==> [5/5] Done! Rebooting into rEFInd Multi-Boot menu (Armada OS / Android)!"
"${FB_CMD[@]}" reboot
