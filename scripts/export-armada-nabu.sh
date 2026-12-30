#!/usr/bin/env bash
set -euo pipefail

# Export the built Armada-Nabu container into:
#  1. armada-nabu-rootfs.img  (plain ext4 rootfs, PARTLABEL=linux, x-systemd.growfs, SELinux permissive)
#  2. armada-nabu.efi         (Unified Kernel Image for rEFInd)
#  3. armada-nabu-dualboot-efi.tar.gz (rEFInd + AndroidBootPkg + armada-nabu.efi + DBKP files)

IMAGE_REF="${1:?usage: export-armada-nabu.sh <container-image> <output-dir> <xiaomi-nabu-fedora-dir>}"
OUT_DIR="${2:?output dir required}"
FEDORA_REF_DIR="${3:?xiaomi-nabu-fedora clone dir required}"
REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"

mkdir -p "$OUT_DIR"
MNT="$OUT_DIR/mnt"
EFI_STAGE="$OUT_DIR/efi-stage"
ROOTFS="$OUT_DIR/armada-nabu-rootfs.img"
mkdir -p "$MNT" "$EFI_STAGE"

CID=""
cleanup() {
    sync || true
    umount -lf "$MNT" 2>/dev/null || true
    if [ -n "$CID" ]; then
        podman rm -f "$CID" 2>/dev/null || true
    fi
    rm -rf "$MNT" "$EFI_STAGE"
}
trap cleanup EXIT

echo "==> [1/6] Creating container from $IMAGE_REF"
CID="$(podman create "$IMAGE_REF")"

echo "==> [2/6] Measuring export size and creating ext4 image"
CONTENT_BYTES="$(podman export "$CID" | wc -c)"
IMG_GB=$(( (CONTENT_BYTES / 1073741824) + 4 ))
[ "$IMG_GB" -lt 12 ] && IMG_GB=12
echo "    Export stream ≈ $((CONTENT_BYTES / 1048576)) MiB -> staging image ${IMG_GB}G"

rm -f "$ROOTFS"
truncate -s "${IMG_GB}G" "$ROOTFS"
mkfs.ext4 -F -L linux "$ROOTFS"
mount -o loop "$ROOTFS" "$MNT"

echo "==> [3/6] Exporting container tree verbatim into ext4"
podman export "$CID" | tar -x -C "$MNT" --xattrs --xattrs-include='*' --numeric-owner
podman rm -f "$CID"
CID=""

echo "==> [4/6] De-bootc for Dual-Boot plain ext4 + extract UKI"
test -f "$MNT/boot/efi/EFI/armada/armada-nabu.efi"
cp -f "$MNT/boot/efi/EFI/armada/armada-nabu.efi" "$OUT_DIR/armada-nabu.efi"

# Clean temporary files inside /boot/efi mountpoint (real ESP mounts here at runtime)
rm -rf "$MNT/boot/efi"
mkdir -p "$MNT/boot/efi" "$MNT/var/mnt/vendor/persist"

# Write clean Dual-Boot fstab
cat > "$MNT/etc/fstab" <<'EOF'
PARTLABEL=linux   /                   ext4  defaults,noatime,x-systemd.growfs  0 1
PARTLABEL=esp     /boot/efi           vfat  umask=0077,nofail                  0 2
PARTLABEL=persist /mnt/vendor/persist ext4  ro,noatime,nofail                  0 0
EOF

# Set SELinux permissive for exported container tree (prevents container_file_t denials)
if [ -f "$MNT/etc/selinux/config" ]; then
    sed -i 's/^SELINUX=enforcing/SELINUX=permissive/' "$MNT/etc/selinux/config"
fi

# Stub bootc OTA wrappers clearly (plain ext4 dual-boot upgrades via re-flash)
for svc in steamos-update steamos-select-branch; do
    cat > "$MNT/usr/bin/$svc" <<'EOF'
#!/usr/bin/env bash
echo "Armada-Nabu Dual-Boot uses a plain ext4 rootfs; download the latest release from github.com/Tsifrokayf/armada-nabu to upgrade." >&2
exit 1
EOF
    chmod 0755 "$MNT/usr/bin/$svc"
done

# Ensure SSH password auth & default armada user credentials (armada / armada) for bring-up
mkdir -p "$MNT/etc/ssh/sshd_config.d"
cat > "$MNT/etc/ssh/sshd_config.d/50-armada-nabu.conf" <<'EOF'
PasswordAuthentication yes
PermitRootLogin yes
EOF
if grep -q '^armada:' "$MNT/etc/passwd"; then
    # Set password "armada" if account is locked
    HASH="$(python3 -c 'import crypt; print(crypt.crypt("armada", crypt.mksalt(crypt.METHOD_SHA512)))' 2>/dev/null || openssl passwd -6 armada)"
    python3 - "$MNT/etc/shadow" "$HASH" <<'PY'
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

# Copy KWin 120Hz rotated output config into armada user's .config too
mkdir -p "$MNT/var/home/armada/.config"
cp -f "$REPO_ROOT/system_files/etc/xdg/kwinoutputconfig.json" "$MNT/var/home/armada/.config/kwinoutputconfig.json"
chown -R 1000:1000 "$MNT/var/home/armada/.config" 2>/dev/null || true

# Prune large unneeded firmware for non-Qualcomm/non-nabu vendors to keep image lean
if [ -d "$MNT/usr/lib/firmware" ]; then
    find "$MNT/usr/lib/firmware" -maxdepth 1 -mindepth 1 \
        ! -name 'qcom' ! -name 'ath*' ! -name 'qca' ! -name 'novatek' \
        ! -name 'cirrus' ! -name 'regulatory*' ! -name 'Lontium' ! -name 'cadence' \
        ! -name 'hexagonfs' ! -name 'lt9611uxc*' \
        -exec rm -rf {} + 2>/dev/null || true
fi

echo "==> [5/6] Building Dual-Boot EFI + DBKP bundle"
mkdir -p "$EFI_STAGE/EFI/armada" "$EFI_STAGE/DBKP"
cp -a "$FEDORA_REF_DIR/efi-template/EFI/." "$EFI_STAGE/EFI/"
cp -f "$REPO_ROOT/efi-config/refind.conf" "$EFI_STAGE/EFI/BOOT/refind.conf"
cp -f "$OUT_DIR/armada-nabu.efi" "$EFI_STAGE/EFI/armada/armada-nabu.efi"
cp -a "$FEDORA_REF_DIR/DBKP/." "$EFI_STAGE/DBKP/"
tar -C "$EFI_STAGE" -czf "$OUT_DIR/armada-nabu-dualboot-efi.tar.gz" EFI DBKP

echo "==> [6/6] Unmounting and shrinking ext4 rootfs"
sync
umount "$MNT"
e2fsck -f -y "$ROOTFS" >/dev/null 2>&1 || true
resize2fs -M "$ROOTFS"
e2fsck -f -y "$ROOTFS" >/dev/null 2>&1 || true

# Align size to 4096 bytes
SZ="$(stat -c %s "$ROOTFS")"
PAD=$(( (SZ + 4095) / 4096 * 4096 ))
[ "$PAD" -gt "$SZ" ] && truncate -s "$PAD" "$ROOTFS"

echo "==> Export complete:"
ls -lh "$ROOTFS" "$OUT_DIR/armada-nabu.efi" "$OUT_DIR/armada-nabu-dualboot-efi.tar.gz"
