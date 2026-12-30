#!/usr/bin/env bash
set -euo pipefail

# Export an already-built Docker image (armada-nabu:latest) on macOS/Linux hosts
# without needing Podman or host ext4 tools: streams `docker export` directly into
# a privileged ARM64 Linux helper container (zero intermediate tar file on disk!)
# that builds + shrinks the ext4 rootfs, extracts armada-nabu.efi UKI, and
# packages the rEFInd + DBKP Dual-Boot bundle.

IMAGE_REF="${1:-armada-nabu:latest}"
OUT_DIR="${2:-$(cd "$(dirname "$0")/.." && pwd)/output}"
FEDORA_REF_DIR="${3:-$(cd "$(dirname "$0")/.." && pwd)/build/xiaomi-nabu-fedora}"
REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"

mkdir -p "$OUT_DIR"

IMG_BYTES="$(docker image inspect --format='{{.Size}}' "$IMAGE_REF")"
IMG_GB=$(( (IMG_BYTES / 1073741824) + 5 ))
[ "$IMG_GB" -lt 14 ] && IMG_GB=14

echo "==> [1/3] Creating container from $IMAGE_REF (image $((IMG_BYTES / 1048576)) MiB -> ${IMG_GB}G sparse ext4)"
CID="$(docker create --platform linux/arm64 "$IMAGE_REF")"
trap 'docker rm -f "$CID" >/dev/null 2>&1 || true' EXIT

echo "==> [2/3] Streaming container tree directly into ext4 rootfs inside privileged ARM64 helper"
docker export "$CID" | docker run -i --rm --privileged --platform linux/arm64 \
  -e IMG_GB="$IMG_GB" \
  -v "$OUT_DIR:/out" \
  -v "$REPO_ROOT:/repo:ro" \
  -v "$FEDORA_REF_DIR:/fedora-ref:ro" \
  debian:bookworm-slim bash -c '
set -euo pipefail
exec 3<&0 </dev/null
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq >&2
apt-get install -y -qq --no-install-recommends e2fsprogs dosfstools python3 openssl tar gzip zstd android-sdk-libsparse-utils >&2

ROOTFS=/out/armada-nabu-rootfs.img
MNT=/tmp/armada_mnt
EFI_STAGE=/tmp/efi_stage
rm -rf "$ROOTFS" "$MNT" "$EFI_STAGE"
mkdir -p "$MNT" "$EFI_STAGE"

truncate -s "${IMG_GB}G" "$ROOTFS"
mkfs.ext4 -F -L linux -E lazy_itable_init=1,lazy_journal_init=1 "$ROOTFS" >&2
mount -o loop "$ROOTFS" "$MNT"
trap "sync; umount -lf $MNT 2>/dev/null || true" EXIT

echo "    Unpacking Armada OS rootfs stream into ext4..." >&2
tar -xf - -C "$MNT" --numeric-owner <&3
exec 3<&-

test -f "$MNT/boot/efi/EFI/armada/armada-nabu.efi"
cp -f "$MNT/boot/efi/EFI/armada/armada-nabu.efi" /out/armada-nabu.efi

rm -rf "$MNT/boot/efi"
mkdir -p "$MNT/boot/efi" "$MNT/var/mnt/vendor/persist"

cat > "$MNT/etc/fstab" <<EOF
PARTLABEL=linux   /                   ext4  defaults,noatime,x-systemd.growfs  0 1
PARTLABEL=esp     /boot/efi           vfat  umask=0077,nofail                  0 2
PARTLABEL=persist /mnt/vendor/persist ext4  ro,noatime,nofail                  0 0
EOF

if [ -f "$MNT/etc/selinux/config" ]; then
    sed -i "s/^SELINUX=enforcing/SELINUX=permissive/" "$MNT/etc/selinux/config"
fi

for svc in steamos-update steamos-select-branch; do
    cat > "$MNT/usr/bin/$svc" <<EOF
#!/usr/bin/env bash
echo "Armada-Nabu Dual-Boot uses a plain ext4 rootfs; download the latest release from github.com/Tsifrokayf/armada-nabu to upgrade." >&2
exit 1
EOF
    chmod 0755 "$MNT/usr/bin/$svc"
done

mkdir -p "$MNT/etc/ssh/sshd_config.d"
cat > "$MNT/etc/ssh/sshd_config.d/50-armada-nabu.conf" <<EOF
PasswordAuthentication yes
PermitRootLogin yes
EOF

if grep -q "^armada:" "$MNT/etc/passwd"; then
    HASH="$(openssl passwd -6 armada)"
    python3 - "$MNT/etc/shadow" "$HASH" <<PY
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

mkdir -p "$MNT/var/home/armada/.config"
cp -f /repo/system_files/etc/xdg/kwinoutputconfig.json "$MNT/var/home/armada/.config/kwinoutputconfig.json"
chown -R 1000:1000 "$MNT/var/home/armada/.config" 2>/dev/null || true

if [ -d "$MNT/usr/lib/firmware" ]; then
    find "$MNT/usr/lib/firmware" -maxdepth 1 -mindepth 1 \
        ! -name "qcom" ! -name "ath*" ! -name "qca" ! -name "novatek" \
        ! -name "cirrus" ! -name "regulatory*" ! -name "Lontium" ! -name "cadence" \
        ! -name "hexagonfs" ! -name "lt9611uxc*" \
        -exec rm -rf {} + 2>/dev/null || true
fi

echo "==> [3/3] Packaging rEFInd + UKI + DBKP and shrinking ext4..." >&2
mkdir -p "$EFI_STAGE/EFI/armada" "$EFI_STAGE/DBKP"
cp -a /fedora-ref/efi-template/EFI/. "$EFI_STAGE/EFI/"
cp -f /repo/efi-config/refind.conf "$EFI_STAGE/EFI/BOOT/refind.conf"
cp -f /out/armada-nabu.efi "$EFI_STAGE/EFI/armada/armada-nabu.efi"
cp -a /fedora-ref/DBKP/. "$EFI_STAGE/DBKP/"
tar -C "$EFI_STAGE" -czf /out/armada-nabu-dualboot-efi.tar.gz EFI DBKP

sync
umount "$MNT"
trap - EXIT

e2fsck -f -y "$ROOTFS" >/dev/null 2>&1 || true
resize2fs -M "$ROOTFS"
e2fsck -f -y "$ROOTFS" >/dev/null 2>&1 || true
SZ=$(stat -c %s "$ROOTFS")
PAD=$(( (SZ + 4095) / 4096 * 4096 ))
[ "$PAD" -gt "$SZ" ] && truncate -s "$PAD" "$ROOTFS"
ls -lh "$ROOTFS" /out/armada-nabu.efi /out/armada-nabu-dualboot-efi.tar.gz
'

docker rm -f "$CID" >/dev/null 2>&1 || true
CID=""
cp -f "$REPO_ROOT/scripts/flash-dualboot.sh" "$OUT_DIR/flash-dualboot.sh"
chmod +x "$OUT_DIR/flash-dualboot.sh"
echo "==> Local Docker export finished!"
ls -lh "$OUT_DIR"
