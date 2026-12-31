#!/usr/bin/env bash
set -euo pipefail

# Armada OS (Xiaomi Pad 5 / nabu) In-Place OTA Updater
# Upgrades an existing Armada OS dual-boot installation without wiping /home or games:
#   - Linux 7.4.0-armada-nabu kernel + modules + DTB + regenerated UKI (with backup)
#   - Decky plugins (Armada Touch Controls + Nabu Power) with RU/EN auto-language
#   - MangoHud SM8150 Adreno 640 / qcom-battery / battery temp & watts overlay
#   - Dual-sensor Adaptive Brightness (nabu-als-bridge), PPS fast-charge + Bypass
#   - DirectInput / Steam Input fixes, PMTU, FEX Multiblock, udev/sysctl/systemd tuning
#
# Usage:
#   sudo armada-nabu-update                              # Download latest bundle from GitHub & apply
#   sudo armada-nabu-update /path/to/armada-nabu-update.tar.gz   # Offline update from local tarball
#   sudo armada-nabu-update --check                      # Check current vs latest GitHub Release
#   curl -fsSL https://raw.githubusercontent.com/Tsifrokayf/armada-nabu/main/scripts/update-armada-nabu.sh | sudo bash

REPO="Tsifrokayf/armada-nabu"
BASE_URL="https://github.com/${REPO}/releases/latest/download"
API_URL="https://api.github.com/repos/${REPO}/releases/latest"
BUNDLE_NAME="armada-nabu-update.tar.gz"
SHA_NAME="${BUNDLE_NAME}.sha256"

FORCE=0
NO_UKI=0
NO_KERNEL=0
CHECK_ONLY=0
LOCAL_TAR=""

usage() {
    cat <<'EOF'
Usage: sudo armada-nabu-update [OPTIONS] [LOCAL_BUNDLE.tar.gz]

Options:
  --check       Show installed build/kernel and latest GitHub release without modifying system
  --no-uki      Skip regenerating /boot/efi/EFI/armada/armada-nabu.efi
  --no-kernel   Skip kernel payload extraction (userspace/plugins/configs only)
  --force       Bypass Xiaomi Pad 5 hardware check
  -h, --help    Show this help
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --check)     CHECK_ONLY=1 ;;
        --no-uki)    NO_UKI=1 ;;
        --no-kernel) NO_KERNEL=1 ;;
        --force)     FORCE=1 ;;
        -h|--help)   usage; exit 0 ;;
        -*)          echo "Unknown option: $1" >&2; usage; exit 2 ;;
        *)           LOCAL_TAR="$1" ;;
    esac
    shift
done

info() { printf '\033[1;36m==>\033[0m %s\n' "$*"; }
ok()   { printf '\033[1;32m[OK]\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m[WARN]\033[0m %s\n' "$*"; }
die()  { printf '\033[1;31m[ERROR]\033[0m %s\n' "$*" >&2; exit 1; }

if [ "$CHECK_ONLY" -eq 1 ]; then
    echo "Installed kernel : $(uname -r) ($(uname -v))"
    if [ -f /etc/armada-nabu-release ]; then
        echo "Installed stamp  :"
        sed 's/^/  /' /etc/armada-nabu-release
    else
        echo "Installed stamp  : (pre-updater build)"
    fi
    if command -v curl >/dev/null 2>&1; then
        info "Checking latest release on github.com/${REPO}..."
        curl -fsSL -H "Accept: application/vnd.github+json" "$API_URL" | python3 -c '
import sys, json
d = json.load(sys.stdin)
print("Latest release   :", d.get("tag_name"), "-", d.get("name"))
print("Published at     :", d.get("published_at"))
for a in d.get("assets", []):
    if "update" in a.get("name", ""):
        sz = a.get("size", 0) // 1048576
        print("Updater asset    :", a["name"], f"({sz} MB)")
' || warn "Could not query GitHub API."
    fi
    exit 0
fi

[ "$(id -u)" -eq 0 ] || die "Please run as root (e.g. sudo armada-nabu-update)"

# 1. Hardware verification
if [ "$FORCE" -eq 0 ]; then
    HW_OK=0
    if [ -r /proc/device-tree/compatible ] && tr '\0' '\n' < /proc/device-tree/compatible | grep -qiE 'xiaomi,nabu|sm8150'; then
        HW_OK=1
    elif [ -r /sys/class/dmi/id/product_name ] && grep -qiE 'Xiaomi Pad 5|Pad 5|nabu' /sys/class/dmi/id/product_name; then
        HW_OK=1
    fi
    [ "$HW_OK" -eq 1 ] || die "This device does not look like Xiaomi Pad 5 (nabu). Pass --force to override."
fi

# 2. Free space sanity check (need >= 350 MB free on / for extraction + dracut initramfs)
AVAIL_KB=$(df -Pk / | awk 'NR==2{print $4}')
if [ "${AVAIL_KB:-0}" -lt 350000 ]; then
    die "Not enough free space on / (have $((AVAIL_KB / 1024)) MB, need >= 350 MB)."
fi

WORKDIR=$(mktemp -d /tmp/armada-nabu-update.XXXXXX)
ESP_MOUNTED_BY_US=0
cleanup() {
    if [ "$ESP_MOUNTED_BY_US" -eq 1 ]; then
        umount /boot/efi 2>/dev/null || true
    fi
    rm -rf "$WORKDIR"
}
trap cleanup EXIT

# 3. Acquire & verify update bundle
TAR_PATH=""
if [ -n "$LOCAL_TAR" ]; then
    [ -f "$LOCAL_TAR" ] || die "Local bundle not found: $LOCAL_TAR"
    TAR_PATH="$LOCAL_TAR"
    if [ -f "${LOCAL_TAR}.sha256" ]; then
        info "Verifying local bundle SHA-256..."
        EXPECTED=$(awk '{print $1}' "${LOCAL_TAR}.sha256")
        ACTUAL=$(sha256sum "$TAR_PATH" | awk '{print $1}')
        [ "$EXPECTED" = "$ACTUAL" ] || die "SHA-256 mismatch! Expected $EXPECTED, got $ACTUAL"
        ok "SHA-256 verified ($ACTUAL)"
    fi
else
    command -v curl >/dev/null 2>&1 || die "curl is required for online update (or pass a local ${BUNDLE_NAME} file)."
    info "Downloading ${BUNDLE_NAME} from github.com/${REPO}..."
    TAR_PATH="${WORKDIR}/${BUNDLE_NAME}"
    SHA_PATH="${WORKDIR}/${SHA_NAME}"
    curl -fL --retry 3 --progress-bar -o "$TAR_PATH" "${BASE_URL}/${BUNDLE_NAME}"
    if curl -fsSL -o "$SHA_PATH" "${BASE_URL}/${SHA_NAME}" 2>/dev/null; then
        EXPECTED=$(awk '{print $1}' "$SHA_PATH")
        ACTUAL=$(sha256sum "$TAR_PATH" | awk '{print $1}')
        [ "$EXPECTED" = "$ACTUAL" ] || die "Downloaded bundle SHA-256 mismatch! Expected $EXPECTED, got $ACTUAL"
        ok "SHA-256 verified ($ACTUAL)"
    else
        warn "SHA-256 file not found alongside release asset; verifying tarball structure instead."
    fi
fi

info "Extracting update bundle..."
STAGE="${WORKDIR}/stage"
mkdir -p "$STAGE"
tar -xzf "$TAR_PATH" -C "$STAGE"
[ -d "${STAGE}/system_files" ] || die "Invalid update bundle: missing system_files/"
[ -f "${STAGE}/kernel/kernel-release.txt" ] || die "Invalid update bundle: missing kernel/kernel-release.txt"

KVER="$(tr -d '\r\n' < "${STAGE}/kernel/kernel-release.txt")"
BUILD_VERSION="unknown"
[ -f "${STAGE}/VERSION" ] && BUILD_VERSION="$(tr -d '\r\n' < "${STAGE}/VERSION")"
info "Applying Armada OS nabu update (${BUILD_VERSION}, kernel ${KVER})"

# 4. Install updated kernel payload
if [ "$NO_KERNEL" -eq 0 ] && [ -f "${STAGE}/kernel/nabu-kernel-payload.tar.gz" ]; then
    info "[1/6] Installing Linux ${KVER} kernel, modules, and DTB..."
    tar -C / -xzf "${STAGE}/kernel/nabu-kernel-payload.tar.gz"
    test -f "/usr/lib/modules/${KVER}/vmlinuz" || die "vmlinuz missing after kernel extraction"
    test -f "/usr/lib/modules/${KVER}/dtb/qcom/sm8150-xiaomi-nabu.dtb" || die "nabu DTB missing after kernel extraction"
    depmod -a "${KVER}"
    ok "Kernel ${KVER} installed"
else
    warn "Skipping kernel payload (--no-kernel or not present in bundle)."
fi

# 5. Apply system_files while preserving user per-game tweaks in /etc/armada/game-tweaks.json
info "[2/6] Updating system configs, daemons, MangoHud bridge, and Decky plugins..."
SAVED_TWEAKS=""
if [ -f /etc/armada/game-tweaks.json ]; then
    SAVED_TWEAKS="${WORKDIR}/old-game-tweaks.json"
    cp -f /etc/armada/game-tweaks.json "$SAVED_TWEAKS"
fi

# Clean old bundled plugin copies first so removed files don't linger
rm -rf /usr/share/decky-plugins/armada-touch-controls /usr/share/decky-plugins/armada-nabu-power /usr/share/decky-plugins/armada-auto-opt
cp -r --no-preserve=ownership "${STAGE}/system_files/." /
chown -R root:root /etc/sudoers.d/99-armada-nabu-touch /etc/MangoHud /usr/share/decky-plugins/armada-touch-controls /usr/share/decky-plugins/armada-nabu-power /usr/share/decky-plugins/armada-auto-opt /usr/libexec/armada/armada-game-opt 2>/dev/null || true
chown root:root /etc /etc/sudoers.d /usr /usr/bin /usr/lib64 /usr/local /usr/local/bin 2>/dev/null || true
chmod 0755 /etc/sudoers.d 2>/dev/null || true

# Merge user's per-game tweaks back if they had custom entries
if [ -n "$SAVED_TWEAKS" ] && [ -f /etc/armada/game-tweaks.json ]; then
    python3 - "$SAVED_TWEAKS" /etc/armada/game-tweaks.json <<'PY' || true
import json, sys
old_p, new_p = sys.argv[1], sys.argv[2]
old_d = json.loads(open(old_p, encoding="utf-8").read())
new_d = json.loads(open(new_p, encoding="utf-8").read())
if isinstance(old_d, dict) and isinstance(old_d.get("games"), dict) and old_d["games"]:
    new_d["games"] = old_d["games"]
    open(new_p, "w", encoding="utf-8").write(json.dumps(new_d, indent=2) + "\n")
PY
fi

# Clean stale uncompressed Adreno 640 SQE/GMU firmware if newer .xz copies exist
if [ -f /usr/lib/firmware/qcom/a630_sqe.fw.xz ]; then rm -f /usr/lib/firmware/qcom/a630_sqe.fw; fi
if [ -f /usr/lib/firmware/qcom/a640_gmu.bin.xz ]; then rm -f /usr/lib/firmware/qcom/a640_gmu.bin; fi

# Enable FEX-Emu Multiblock JIT if present
if [ -f /usr/share/fex-emu/Config.json ]; then
    python3 -c 'import json, pathlib; p=pathlib.Path("/usr/share/fex-emu/Config.json"); d=json.loads(p.read_text()); d.setdefault("Config",{})["Multiblock"]="1"; p.write_text(json.dumps(d,indent=2)+"\n")' 2>/dev/null || true
fi

# Idempotently patch Armada device-env, power-profiles.conf, and gamescope device-quirks
python3 - <<'PY' || true
from pathlib import Path

de = Path("/usr/libexec/armada/device-env")
if de.exists():
    txt = de.read_text(encoding="utf-8")
    changed = False
    if '"Xiaomi Pad 5")' not in txt and "    *) profile= ;;" in txt:
        txt = txt.replace("    *) profile= ;;", '    "Xiaomi Pad 5") profile=xiaomi-nabu ;;\n    *) profile= ;;', 1)
        changed = True
    if "SM8150)" not in txt and "    SM8250)" in txt:
        sm8150 = (
            '    SM8150)\n'
            '        : "${ARMADA_LITTLE_CORES=0-3}"\n'
            '        : "${ARMADA_BIG_CORES=4-7}"\n'
            '        : "${ARMADA_PRIME_CORES=7}"\n'
            '        : "${ARMADA_IRQ_CORES=0-3}"\n'
            '        : "${ARMADA_GPU_STOCK_MAX_MHZ:=692}"\n'
            '        ;;\n'
        )
        txt = txt.replace("    SM8250)", sm8150 + "    SM8250)", 1)
        changed = True
    if changed:
        de.write_text(txt, encoding="utf-8")

pp = Path("/usr/share/armada/power-profiles.conf")
if pp.exists():
    ptxt = pp.read_text(encoding="utf-8")
    if "[underclock.SM8150.small]" not in ptxt:
        ptxt += """
[underclock.SM8150.small]
cpu_max_policy0=1785600
cpu_max_policy4=2227200
cpu_max_policy7=2553600

[underclock.SM8150.medium]
cpu_max_policy0=1785600
cpu_max_policy4=1939200
cpu_max_policy7=2246400

[underclock.SM8150.large]
cpu_max_policy0=1516800
cpu_max_policy4=1612800
cpu_max_policy7=1843200
"""
        pp.write_text(ptxt, encoding="utf-8")

dq = Path("/usr/share/gamescope-session-plus/device-quirks")
if dq.exists():
    dtxt = dq.read_text(encoding="utf-8")
    if "Xiaomi Pad 5" not in dtxt:
        dtxt += """
if [[ "$SYS_ID" == *"Xiaomi Pad 5"* || "$SYS_ID" == *"Pad 5"* ]]; then
  ORIENTATION=right
  CUSTOM_REFRESH_RATES=60,120
  OUTPUT_CONNECTOR='*,DSI-1'
  FAKE_OUTPUT_MM=236x148

  export STEAM_DISPLAY_REFRESH_LIMITS=60,120
  export STEAM_ENABLE_DYNAMIC_BACKLIGHT=1
fi
"""
        dq.write_text(dtxt, encoding="utf-8")
PY

# Permissions & capabilities
for bin in \
    /usr/libexec/armada/armada-game-opt \
    /usr/libexec/armada/armada-nabu-ppsd \
    /usr/libexec/armada/armada-nabu-isolator \
    /usr/libexec/armada/armada-nabu-wifi-bdf \
    /usr/libexec/armada/armada-usbgadget \
    /usr/libexec/armada/gamescope-nabu \
    /usr/libexec/armada/nabu-als-bridge \
    /usr/libexec/armada/nabu-hud-batt \
    /usr/libexec/armada/nabu-touch-matrix \
    /usr/share/decky-plugins/armada-touch-controls/bin/armada-touch-overlay \
    /usr/share/decky-plugins/armada-auto-opt/launch.sh \
    /usr/lib64/libVkLayer_armada_nabu_gs_opt.so \
    /usr/lib64/libnabu-mango-shim.so \
    /usr/libexec/nabu/nabu-uki-regenerate \
    /usr/local/bin/mangoapp \
    /usr/bin/armada-game-opt \
    /usr/bin/armada-nabu-charge-status \
    /usr/bin/armada-nabu-perf-status \
    /usr/bin/armada-nabu-update \
    /usr/bin/nabu-bypass \
    /usr/bin/steam-now; do
    [ -e "$bin" ] && chmod 0755 "$bin"
done
[ -f /etc/sudoers.d/99-armada-nabu-touch ] && chmod 0440 /etc/sudoers.d/99-armada-nabu-touch
setcap cap_sys_nice=eip /usr/bin/gamescope 2>/dev/null || true
ok "System files and permissions updated"

# 6. Sync Decky plugins (Armada Touch Controls + Nabu Power + Auto-Optimizer) into user's homebrew/plugins
info "[3/6] Syncing Decky plugins (Armada Touch Controls, Nabu Power & Auto-Optimizer)..."
if [ -x /usr/lib/decky-loader/armada-decky-sync ]; then
    /usr/lib/decky-loader/armada-decky-sync || true
fi
# Also ensure bundled plugins exist for any user with ~/homebrew/plugins (e.g. armada)
for hb in /var/home/armada/homebrew /home/armada/homebrew; do
    if [ -d "$hb" ]; then
        mkdir -p "${hb}/plugins"
        for plug in armada-touch-controls armada-nabu-power armada-auto-opt; do
            if [ -d "/usr/share/decky-plugins/${plug}" ]; then
                rm -rf "${hb}/plugins/${plug}"
                cp -a "/usr/share/decky-plugins/${plug}" "${hb}/plugins/${plug}"
                chown -R armada:armada "${hb}/plugins/${plug}" 2>/dev/null || true
            fi
        done
        break
    fi
done
ok "Decky plugins synced (user settings preserved)"

# 7. Reload systemd, enable new services, apply tmpfiles/sysctl/udev
info "[4/6] Enabling services and applying sysctl / udev / tmpfiles..."
systemctl daemon-reload || true
systemctl enable \
    nabu-dsp-boot.service \
    nabu-tablet-mode.service \
    nabu-als-bridge.service \
    armada-nabu-ppsd.service \
    armada-nabu-isolator.service \
    armada-nabu-wifi-bdf.service \
    armada-usbgadget.service \
    sshd.service || true
systemctl --global enable nabu-autobrightness.service 2>/dev/null || true
systemd-tmpfiles --create /etc/tmpfiles.d/90-armada-nabu-mm.conf /etc/tmpfiles.d/95-nabu-charge-control.conf 2>/dev/null || true
sysctl --system >/dev/null 2>&1 || true
udevadm control --reload-rules 2>/dev/null || true
udevadm trigger --subsystem-match=input --subsystem-match=iio --subsystem-match=power_supply 2>/dev/null || true
ok "Services and kernel tunables applied"

# 8. Regenerate UKI on ESP (with backup!)
if [ "$NO_UKI" -eq 0 ] && [ "$NO_KERNEL" -eq 0 ]; then
    info "[5/6] Regenerating Unified Kernel Image (/boot/efi/EFI/armada/armada-nabu.efi)..."
    mkdir -p /boot/efi
    if ! mountpoint -q /boot/efi; then
        ESP_DEV=$(blkid -t PARTLABEL=esp -o device 2>/dev/null | head -n1 || true)
        [ -n "$ESP_DEV" ] || ESP_DEV="/dev/disk/by-partlabel/esp"
        if [ -b "$ESP_DEV" ]; then
            mount "$ESP_DEV" /boot/efi
            ESP_MOUNTED_BY_US=1
        else
            die "ESP partition (PARTLABEL=esp) is not mounted and could not be found. Mount /boot/efi and re-run (or pass --no-uki)."
        fi
    fi

    if [ -f /boot/efi/EFI/armada/armada-nabu.efi ]; then
        cp -f /boot/efi/EFI/armada/armada-nabu.efi /boot/efi/EFI/armada/armada-nabu.efi.pre-update
        ok "Backed up previous UKI to /boot/efi/EFI/armada/armada-nabu.efi.pre-update"
    fi

    /usr/libexec/nabu/nabu-uki-regenerate "${KVER}"
    rm -f "/boot/initramfs-${KVER}.img"
    sync
    ok "UKI rebuilt for kernel ${KVER}"
else
    warn "[5/6] Skipping UKI rebuild (--no-uki or --no-kernel)."
fi

# 9. Stamp release metadata & restart safe background services
info "[6/6] Writing release stamp & refreshing background daemons..."
cat > /etc/armada-nabu-release <<EOF
VERSION=${BUILD_VERSION}
KERNEL=${KVER}
UPDATED_AT=$(date -u +"%Y-%m-%dT%H:%M:%SZ")
EOF

systemctl restart armada-nabu-ppsd.service 2>/dev/null || true
systemctl restart nabu-als-bridge.service 2>/dev/null || true
if systemctl is-active --quiet plugin_loader.service 2>/dev/null; then
    systemctl restart plugin_loader.service 2>/dev/null || true
fi

echo ""
ok "Armada OS (Xiaomi Pad 5) update ${BUILD_VERSION} completed!"
echo "    Please reboot ('sudo reboot') to boot the updated Linux ${KVER} kernel"
echo "    and activate the new MangoHud / SteamOS overlay changes."
