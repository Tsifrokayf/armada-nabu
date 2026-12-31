#!/usr/bin/env bash
set -euo pipefail

# Fast single-pass Armada OS builder & ext4 rootfs exporter for macOS/Linux Docker.
# Avoids legacy Docker multi-layer commit overhead on 16 GB bootc base images by
# applying the exact Containerfile customization inside one ephemeral privileged
# ARM64 container, generating the UKI (armada-nabu.efi), streaming the customized
# tree directly into a sparse ext4 rootfs on the host volume, shrinking it, and
# packaging the rEFInd + DBKP Dual-Boot bundle.

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BASE_IMAGE="${BASE_IMAGE:-ghcr.io/armada-os/armada:testing}"
OUT_DIR="${1:-$REPO_ROOT/output}"
FEDORA_REF_DIR="${2:-$REPO_ROOT/build/xiaomi-nabu-fedora}"

test -f "$REPO_ROOT/build/kernel/nabu-kernel-payload.tar.gz"
test -f "$REPO_ROOT/build/kernel/kernel-release.txt"
test -d "$REPO_ROOT/build/nabu-rpm-repo/repodata"
test -d "$FEDORA_REF_DIR/efi-template/EFI"
test -d "$FEDORA_REF_DIR/DBKP"

mkdir -p "$OUT_DIR"

echo "==> Single-pass Armada OS (Xiaomi Pad 5) build + ext4 export"
echo "    Base image : $BASE_IMAGE"
echo "    Output dir : $OUT_DIR"

docker run --rm -i --privileged --platform linux/arm64 \
  -e OUTPUT_FORMAT="${OUTPUT_FORMAT:-simg}" \
  -v "$REPO_ROOT:/repo:ro" \
  -v "$FEDORA_REF_DIR:/fedora-ref:ro" \
  -v "$OUT_DIR:/out" \
  "$BASE_IMAGE" bash -s <<'CONTAINER_EOF'
set -euxo pipefail

KVER="$(tr -d "\r\n" < /repo/build/kernel/kernel-release.txt)"
echo "==> [1/7] Installing custom Linux ${KVER} kernel payload"
rm -rf /usr/lib/modules/* /boot/vmlinuz-* /boot/initramfs-* /boot/dtb* 2>/dev/null || true
tar -C / -xzf /repo/build/kernel/nabu-kernel-payload.tar.gz
test -f "/usr/lib/modules/${KVER}/vmlinuz"
test -f "/usr/lib/modules/${KVER}/dtb/qcom/sm8150-xiaomi-nabu.dtb"
depmod -a "${KVER}"

echo "==> [2/7] Installing Xiaomi Pad 5 RPMs, firmware, ALSA UCM2, DSP, VA-API, UKI & SSH"
dnf install -y \
    --disablerepo="terra*" \
    --repofrompath="nabu,file:///repo/build/nabu-rpm-repo" \
    --nogpgcheck \
    --setopt=install_weak_deps=False \
    --allowerasing \
    xiaomi-nabu-firmware \
    xiaomi-nabu-alsa \
    nabu-autobrightness \
    nabu-pmac \
    nabu-torch \
    psmisc \
    qrtr \
    rmtfs \
    tqftpserv \
    systemd-ukify \
    systemd-boot-unsigned \
    dracut \
    openssh-server \
    e2fsprogs \
    dosfstools \
    android-tools \
    openssl \
    tar \
    gzip \
    zstd
# nabu-tablet-mode requires hexagonrpcd (provided by Armada's newer hexagonrpc 0.5.0);
# libssc 0.4.4-3 + iio-sensor-proxy 3.9-7 add Qualcomm SSC over QRTR for accel/ALS auto-rotate.
rpm -Uvh --nodeps --nosignature \
    /repo/build/nabu-rpm-repo/nabu-tablet-mode-*.rpm \
    /repo/build/nabu-rpm-repo/libssc-*.rpm \
    /repo/build/nabu-rpm-repo/iio-sensor-proxy-*.rpm
# Remove stale uncompressed Adreno 640 SQE (0x016ee190) / GMU from xiaomi-nabu-firmware
# so the kernel loads qcom-firmware's newer a630_sqe.fw.xz (0x016ee207) & a640_gmu.bin.xz.
if test -f /usr/lib/firmware/qcom/a630_sqe.fw.xz; then rm -f /usr/lib/firmware/qcom/a630_sqe.fw; fi
if test -f /usr/lib/firmware/qcom/a640_gmu.bin.xz; then rm -f /usr/lib/firmware/qcom/a640_gmu.bin; fi
# Enable FEX-Emu Multiblock JIT (+29-47% x86/x64 CPU speed on Snapdragon 860; per-app AppConfig still overrides)
python3 -c 'import json, pathlib; p=pathlib.Path("/usr/share/fex-emu/Config.json"); d=json.loads(p.read_text()); d.setdefault("Config",{})["Multiblock"]="1"; p.write_text(json.dumps(d,indent=2)+"\n")'
dnf clean all || true
rm -rf /var/cache/dnf/* /var/cache/libdnf5/* 2>/dev/null || true

echo "==> [3/7] Installing Xiaomi Pad 5 Armada device profile, PPS fast-charge daemon & system files"
cp -a /repo/system_files/. /
chmod 0755 \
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
    /usr/bin/steam-now
chown -R root:root \
    /usr/share/decky-plugins/armada-touch-controls \
    /usr/share/decky-plugins/armada-nabu-power \
    /usr/share/decky-plugins/armada-auto-opt \
    /usr/libexec/armada/armada-game-opt \
    /usr/libexec/armada/nabu-als-bridge \
    /usr/libexec/armada/nabu-hud-batt \
    /usr/libexec/armada/armada-nabu-ppsd \
    /usr/lib64/libnabu-mango-shim.so \
    /usr/local/bin/mangoapp \
    /etc/MangoHud \
    /etc/systemd/system/hexagonrpcd-sdsp.service.d \
    /etc/inputplumber/devices/05-armada-touch-ignore.yaml
chmod 0440 /etc/sudoers.d/99-armada-nabu-touch
setcap cap_sys_nice=eip /usr/bin/gamescope 2>/dev/null || true

echo "==> [4/7] Patching Armada device-env & power-profiles.conf for Xiaomi Pad 5 (SM8150-AC)"
python3 - <<'PY'
from pathlib import Path

de = Path("/usr/libexec/armada/device-env")
txt = de.read_text(encoding="utf-8")

if "\"Xiaomi Pad 5\")" not in txt:
    anchor = "    *) profile= ;;"
    assert anchor in txt, "device-env model case anchor missing"
    txt = txt.replace(anchor, "    \"Xiaomi Pad 5\") profile=xiaomi-nabu ;;\n" + anchor, 1)

if "SM8150)" not in txt:
    soc_anchor = "    SM8250)"
    assert soc_anchor in txt, "device-env SM8250 case anchor missing"
    sm8150_case = """    SM8150)
        : "${ARMADA_LITTLE_CORES=0-3}"
        : "${ARMADA_BIG_CORES=4-7}"
        : "${ARMADA_PRIME_CORES=7}"
        : "${ARMADA_IRQ_CORES=0-3}"
        : "${ARMADA_GPU_STOCK_MAX_MHZ:=692}"
        ;;
"""
    txt = txt.replace(soc_anchor, sm8150_case + soc_anchor, 1)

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

# Patch /usr/share/gamescope-session-plus/device-quirks so Gamescope gets
# --force-orientation right, 60/120 Hz, DSI-1, and 236x148 mm (handles both DMI "Pad 5" & DT "Xiaomi Pad 5")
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

echo "==> Verifying device-env output for Xiaomi Pad 5:"
ARMADA_MODEL="Xiaomi Pad 5" /usr/libexec/armada/device-env | grep -E "ARMADA_(DEVICE_ID|SOC_CLASS|GPU_STOCK_MAX_MHZ|PANEL_ORIENTATION|LITTLE_CORES|BIG_CORES|PRIME_CORES)="

echo "==> [5/7] Enabling Xiaomi Pad 5 services & masking bootc/handheld-only services"
mkdir -p /var/mnt/vendor/persist /boot/efi/EFI/armada
systemctl enable \
    nabu-dsp-boot.service \
    nabu-tablet-mode.service \
    nabu-als-bridge.service \
    armada-nabu-ppsd.service \
    armada-nabu-isolator.service \
    armada-nabu-wifi-bdf.service \
    armada-usbgadget.service \
    sshd.service \
    NetworkManager.service \
    bluetooth.service \
    tqftpserv.service \
    rmtfs.service \
    hexagonrpcd-sdsp.service \
    hexagonrpcd-resume.service || true
systemctl --global enable nabu-autobrightness.service 2>/dev/null || true

for u in \
    pd-mapper.service \
    armada-esp-rename.service \
    armada-bootimg-sync.service \
    armada-update-reserve.service \
    armada-boot-hotkeys.service \
    armada-controller-type.service \
    armada-mtp.service \
    bootc-generic-growpart.service \
    bootc-fetch-apply-updates.timer \
    bootc-fetch-apply-updates.service \
    ostree-remount.service \
    ostree-finalize-staged.service; do
    systemctl mask "$u" 2>/dev/null || true
done

echo "==> [6/7] Generating Unified Kernel Image (armada-nabu.efi) & auditing baked optimizations"
/usr/libexec/nabu/nabu-uki-regenerate "${KVER}"
test -s /boot/efi/EFI/armada/armada-nabu.efi
cp -f /boot/efi/EFI/armada/armada-nabu.efi /out/armada-nabu.efi
ls -lh /out/armada-nabu.efi

# Self-check all critical Xiaomi Pad 5 optimizations before exporting rootfs
test -f /usr/lib/firmware/qcom/a630_sqe.fw.xz
test ! -f /usr/lib/firmware/qcom/a630_sqe.fw
test -x /usr/lib64/libVkLayer_armada_nabu_gs_opt.so
test -x /usr/libexec/armada/gamescope-nabu
test -x /usr/libexec/armada/armada-nabu-isolator
test -x /usr/libexec/armada/armada-nabu-wifi-bdf
test -x /usr/libexec/armada/armada-nabu-ppsd
test -x /usr/libexec/armada/nabu-als-bridge
test -f /etc/udev/rules.d/95-nabu-virtual-als.rules
test -f /usr/share/steamos-manager/devices/sm8150.toml
grep -q "CONFIG_ANDROID_BINDER_IPC_RUST=y" "/usr/lib/modules/${KVER}/config"
grep -q "CONFIG_EROFS_FS=y" "/usr/lib/modules/${KVER}/config"
grep -q "CONFIG_NABU_VIRTUAL_ALS=y" "/usr/lib/modules/${KVER}/config"
grep -q "STEAM_ENABLE_DYNAMIC_BACKLIGHT=1" /etc/gamescope-session-plus/sessions.d/steam
test -x /usr/share/decky-plugins/armada-touch-controls/bin/armada-touch-overlay
test -f /usr/share/decky-plugins/armada-touch-controls/dist/index.js
test -f /usr/share/decky-plugins/armada-nabu-power/main.py
test -f /usr/share/decky-plugins/armada-nabu-power/dist/index.js
test -x /usr/libexec/armada/armada-game-opt
test -x /usr/bin/armada-game-opt
test -x /usr/share/decky-plugins/armada-auto-opt/launch.sh
test -f /usr/share/decky-plugins/armada-auto-opt/main.py
test -f /usr/share/decky-plugins/armada-auto-opt/dist/index.js
test -x /usr/bin/nabu-bypass
test -x /usr/bin/armada-nabu-update
test -x /usr/lib64/libnabu-mango-shim.so
test -x /usr/libexec/armada/nabu-hud-batt
test -x /usr/local/bin/mangoapp
test -f /etc/MangoHud/presets.conf
test -f /etc/environment.d/60-nabu-mangohud.conf
test -f /etc/udev/rules.d/98-nabu-hide-touchpad-joystick.rules
test -f /etc/tmpfiles.d/95-nabu-charge-control.conf
test -f /etc/udev/rules.d/60-media.rules
test -f /etc/udev/rules.d/61-armada-nabu-bt-hidraw.rules
test -f /etc/tmpfiles.d/90-armada-nabu-mm.conf
test -f /etc/systemd/system/user-.slice.d/90-armada-nabu-tasks.conf
test -f /etc/wireplumber/wireplumber.conf.d/60-nabu-bluez-hq.conf
test -f "/usr/lib/modules/${KVER}/kernel/drivers/nvmem/nvmem_qcom-spmi-sdam.ko"
grep -q '"Multiblock": "1"' /usr/share/fex-emu/Config.json
grep -q "audit=0" /etc/kernel/cmdline
echo "    All Xiaomi Pad 5 optimizations verified in image tree!"

# Remove initramfs copy from /boot (already embedded inside UKI) and prune non-nabu firmware
rm -f "/boot/initramfs-${KVER}.img"
if [ -d /usr/lib/firmware ]; then
    find /usr/lib/firmware -maxdepth 1 -mindepth 1 \
        ! -name "qcom" ! -name "ath*" ! -name "qca" ! -name "novatek" \
        ! -name "cirrus" ! -name "regulatory*" ! -name "Lontium" ! -name "cadence" \
        ! -name "hexagonfs" ! -name "lt9611uxc*" \
        -exec rm -rf {} + 2>/dev/null || true
fi

# Configure target rootfs identity, fstab, SSH, default user password & KWin output
rm -rf /boot/efi
mkdir -p /boot/efi /var/mnt/vendor/persist

cat > /etc/fstab <<'EOF'
PARTLABEL=linux   /                   ext4  defaults,noatime,x-systemd.growfs  0 1
PARTLABEL=esp     /boot/efi           vfat  umask=0077,nofail                  0 2
PARTLABEL=persist /mnt/vendor/persist ext4  ro,noatime,nofail                  0 0
EOF

if [ -f /etc/selinux/config ]; then
    sed -i "s/^SELINUX=enforcing/SELINUX=permissive/" /etc/selinux/config
fi

for svc in steamos-update steamos-select-branch; do
    cat > "/usr/bin/$svc" <<'EOF'
#!/usr/bin/env bash
echo "Armada-Nabu Dual-Boot uses a plain ext4 rootfs; run 'sudo armada-nabu-update' (or download armada-nabu-update.tar.gz from github.com/Tsifrokayf/armada-nabu) to upgrade in place." >&2
exit 1
EOF
    chmod 0755 "/usr/bin/$svc"
done

mkdir -p /etc/ssh/sshd_config.d
cat > /etc/ssh/sshd_config.d/50-armada-nabu.conf <<'EOF'
PasswordAuthentication yes
PermitRootLogin yes
EOF

if grep -q "^armada:" /etc/passwd; then
    HASH="$(openssl passwd -6 armada)"
    python3 - /etc/shadow "$HASH" <<'PY'
import sys
p, h = sys.argv[1], sys.argv[2]
lines = open(p).read().splitlines()
out = []
for line in lines:
    if line.startswith("armada:"):
        parts = line.split(":")
        parts[1] = h
        line = ":".join(parts)
    out.append(line)
open(p, "w").write("\n".join(out) + "\n")
PY
fi

mkdir -p /var/home/armada/.config
cp -f /repo/system_files/etc/xdg/kwinoutputconfig.json /var/home/armada/.config/kwinoutputconfig.json
chown -R 1000:1000 /var/home/armada/.config 2>/dev/null || true

# Pre-seed bundled Decky plugins (Armada Touch Controls + Nabu Power) into /var/home/armada/homebrew/plugins
# (armada-decky-sync.service also keeps them synced on boot).
if [ -x /usr/lib/decky-loader/armada-decky-sync ]; then
    /usr/lib/decky-loader/armada-decky-sync || true
fi
mkdir -p /var/home/armada/homebrew/plugins /var/home/armada/homebrew/settings /var/home/armada/homebrew/services
for plug in armada-touch-controls armada-nabu-power armada-auto-opt; do
    rm -rf "/var/home/armada/homebrew/plugins/${plug}"
    cp -a "/usr/share/decky-plugins/${plug}" "/var/home/armada/homebrew/plugins/${plug}"
done
chown -R 1000:1000 /var/home/armada/homebrew 2>/dev/null || true

cat > /etc/armada-nabu-release <<EOF
VERSION=$(date -u +"%Y.%m.%d")
KERNEL=${KVER}
BUILT_AT=$(date -u +"%Y-%m-%dT%H:%M:%SZ")
EOF

echo "==> [7/7] Creating sparse ext4 rootfs, copying tree, packaging rEFInd/DBKP & shrinking"
OUTPUT_FORMAT="${OUTPUT_FORMAT:-simg}"
if [ "$OUTPUT_FORMAT" = "zst-parts" ]; then
    TMP_AVAIL_KB=$(df -Pk /tmp | awk 'NR==2{print $4}')
    if [ "${TMP_AVAIL_KB:-0}" -ge 13500000 ]; then
        ROOTFS=/tmp/armada-nabu-rootfs.raw.img
    else
        ROOTFS=/out/.armada-nabu-rootfs.raw.img
    fi
else
    ROOTFS=/out/armada-nabu-rootfs.img
fi
MNT=/tmp/armada_mnt
EFI_STAGE=/tmp/efi_stage
rm -rf "$ROOTFS" "$MNT" "$EFI_STAGE" /out/armada-nabu-rootfs.img.zst.part.*
mkdir -p "$MNT" "$EFI_STAGE"

truncate -s 16G "$ROOTFS"
mkfs.ext4 -F -L linux -E lazy_itable_init=1,lazy_journal_init=1 "$ROOTFS"
mount -o loop "$ROOTFS" "$MNT"
trap "sync; umount -lf $MNT 2>/dev/null || true" EXIT

tar --one-file-system --warning=no-file-changed --xattrs --xattrs-include="*" --numeric-owner \
    --exclude="./.dockerenv" \
    --exclude="./out" \
    --exclude="./repo" \
    --exclude="./fedora-ref" \
    --exclude="./proc" \
    --exclude="./sys" \
    --exclude="./dev" \
    --exclude="./run" \
    --exclude="./tmp" \
    --exclude="./var/cache/dnf/*" \
    --exclude="./var/cache/libdnf5/*" \
    -C / -cf - . | tar -C "$MNT" --xattrs --xattrs-include="*" --numeric-owner -xf -

mkdir -p "$MNT/proc" "$MNT/sys" "$MNT/dev" "$MNT/run" "$MNT/tmp" "$MNT/boot/efi" "$MNT/var/mnt/vendor/persist"
chmod 1777 "$MNT/tmp"

# Replace Docker bind-mounted network files cleanly inside target rootfs
printf "armada-nabu\n" > "$MNT/etc/hostname"
cat > "$MNT/etc/hosts" <<'EOF'
127.0.0.1   localhost localhost.localdomain armada-nabu
::1         localhost localhost.localdomain armada-nabu
EOF
rm -f "$MNT/etc/resolv.conf"
ln -sf ../run/systemd/resolve/stub-resolv.conf "$MNT/etc/resolv.conf"

# Package rEFInd + armada-nabu.efi + AndroidBootPkg.efi + DBKP
mkdir -p "$EFI_STAGE/EFI/armada" "$EFI_STAGE/DBKP"
cp -a /fedora-ref/efi-template/EFI/. "$EFI_STAGE/EFI/"
cp -f /repo/efi-config/refind.conf "$EFI_STAGE/EFI/BOOT/refind.conf"
cp -f /out/armada-nabu.efi "$EFI_STAGE/EFI/armada/armada-nabu.efi"
cp -a /fedora-ref/DBKP/. "$EFI_STAGE/DBKP/"
tar -C "$EFI_STAGE" -czf /out/armada-nabu-dualboot-efi.tar.gz EFI DBKP

df -h "$MNT"
sync
umount "$MNT"
trap - EXIT

e2fsck -f -y "$ROOTFS" >/dev/null 2>&1 || true
resize2fs -M "$ROOTFS"
e2fsck -f -y "$ROOTFS" >/dev/null 2>&1 || true
SZ=$(stat -c %s "$ROOTFS")
PAD=$(( (SZ + 4095) / 4096 * 4096 ))
[ "$PAD" -gt "$SZ" ] && truncate -s "$PAD" "$ROOTFS"

if [ "$OUTPUT_FORMAT" = "zst-parts" ]; then
    echo "    Streaming Android sparse image -> zstd (-9) -> <=1900M GitHub release parts..."
    python3 /repo/scripts/raw2simg-stream.py --punch-holes "$ROOTFS" \
        | zstd -T0 -9 --stdout \
        | split -b 1900M - /out/armada-nabu-rootfs.img.zst.part.
    rm -f "$ROOTFS"
    echo "    Verifying reassembled zstd + Android sparse + ext4 superblock integrity..."
    cat /out/armada-nabu-rootfs.img.zst.part.* | zstd -d --stdout | python3 /repo/scripts/raw2simg-stream.py --verify
    ls -lh /out/armada-nabu-rootfs.img.zst.part.* /out/armada-nabu.efi /out/armada-nabu-dualboot-efi.tar.gz
else
    if command -v img2simg >/dev/null 2>&1; then
        echo "    Converting shrunk ext4 to Android sparse image for cross-platform fastboot..."
        img2simg "$ROOTFS" "${ROOTFS}.simg" 4096
        mv -f "${ROOTFS}.simg" "$ROOTFS"
    fi
    ls -lh "$ROOTFS" /out/armada-nabu.efi /out/armada-nabu-dualboot-efi.tar.gz
fi
echo "ROOTFS_EXPORT_SUCCESS"
CONTAINER_EOF

cp -f "$REPO_ROOT/scripts/flash-dualboot.sh" "$OUT_DIR/flash-dualboot.sh"
cp -f "$REPO_ROOT/scripts/update-armada-nabu.sh" "$OUT_DIR/update-armada-nabu.sh"
chmod +x "$OUT_DIR/flash-dualboot.sh" "$OUT_DIR/update-armada-nabu.sh"
for f in flash-dualboot.ps1 flash-dualboot.bat; do
    if [ -f "$REPO_ROOT/scripts/$f" ]; then
        cp -f "$REPO_ROOT/scripts/$f" "$OUT_DIR/$f"
    fi
done
for doc in INSTALL_RU.md INSTALL_EN.md README.md README_EN.md; do
    if [ -f "$REPO_ROOT/$doc" ]; then
        cp -f "$REPO_ROOT/$doc" "$OUT_DIR/$doc"
    fi
done
echo "==> Done! Artifacts in $OUT_DIR:"
ls -lh "$OUT_DIR"
