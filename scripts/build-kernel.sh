#!/usr/bin/env bash
set -euo pipefail

# Build improved Linux 7.4 mainline kernel for Xiaomi Pad 5 (nabu) + Armada OS
# Based on Kumar-Jy/linux (nabu/7.4.y) with:
#  - 3.0 A PMIC SMB5 fast-charge FCC + fast 3s PD APSD fallback (alongside 33W LN8000 PD/PPS)
#  - Armada OS config overlay: sched_ext, FEX/Proton userfaultfd, seccomp, binfmt_misc,
#    full Steam/PlayStation/Xbox/Nintendo gamepad HIDs, ZRAM ZSTD, exFAT/NTFS3, USB gadget

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT_DIR="${1:-$REPO_ROOT/build/kernel}"
LINUX_BRANCH="${LINUX_BRANCH:-nabu/7.4.y}"
LINUX_REPO="${LINUX_REPO:-https://github.com/Kumar-Jy/linux.git}"
SRC_DIR="$OUT_DIR/linux-src"
STAGE_DIR="$OUT_DIR/stage"

mkdir -p "$OUT_DIR" "$STAGE_DIR"

if [ ! -d "$SRC_DIR/.git" ]; then
    echo "==> Cloning $LINUX_REPO ($LINUX_BRANCH)"
    git clone --depth=1 --branch "$LINUX_BRANCH" "$LINUX_REPO" "$SRC_DIR"
fi

cd "$SRC_DIR"
git checkout -- .

echo "==> Applying Armada-Nabu kernel patches"
for patch in "$REPO_ROOT"/kernel/patches/*.patch; do
    [ -f "$patch" ] || continue
    echo "  Applying $(basename "$patch")"
    git apply --check "$patch"
    git apply "$patch"
done

echo "==> Configuring nabu_defconfig + kernel/armada_nabu.config"
MAKE_FLAGS=(ARCH=arm64 "KCFLAGS=-mcpu=cortex-a76 -mtune=cortex-a76")
if [ "${USE_LLVM:-0}" = "1" ]; then
    MAKE_FLAGS+=(LLVM=1)
fi
make "${MAKE_FLAGS[@]}" nabu_defconfig
scripts/kconfig/merge_config.sh -m .config "$REPO_ROOT/kernel/armada_nabu.config"
make "${MAKE_FLAGS[@]}" olddefconfig

# Tag local version cleanly
scripts/config --set-str CONFIG_LOCALVERSION "-armada-nabu"
make "${MAKE_FLAGS[@]}" olddefconfig

echo "==> Building kernel ($(nproc) jobs, flags: ${MAKE_FLAGS[*]})"
make -j"$(nproc)" "${MAKE_FLAGS[@]}" Image modules qcom/sm8150-xiaomi-nabu.dtb

KVER="$(make -s "${MAKE_FLAGS[@]}" kernelrelease)"
echo "==> Staging kernel payload for $KVER"
rm -rf "$STAGE_DIR"
mkdir -p "$STAGE_DIR/usr/lib/modules/$KVER/dtb/qcom"
make "${MAKE_FLAGS[@]}" INSTALL_MOD_PATH="$STAGE_DIR/usr" INSTALL_MOD_STRIP=1 modules_install

# Remove build/source symlinks (container does not need build tree)
rm -f "$STAGE_DIR/usr/lib/modules/$KVER/build" "$STAGE_DIR/usr/lib/modules/$KVER/source"

cp -f arch/arm64/boot/Image "$STAGE_DIR/usr/lib/modules/$KVER/vmlinuz"
cp -f arch/arm64/boot/dts/qcom/sm8150-xiaomi-nabu.dtb "$STAGE_DIR/usr/lib/modules/$KVER/dtb/qcom/sm8150-xiaomi-nabu.dtb"
cp -f .config "$STAGE_DIR/usr/lib/modules/$KVER/config"

depmod -b "$STAGE_DIR/usr" "$KVER" || true

printf '%s\n' "$KVER" > "$OUT_DIR/kernel-release.txt"
tar -C "$STAGE_DIR" -czf "$OUT_DIR/nabu-kernel-payload.tar.gz" usr
ls -lh "$OUT_DIR/nabu-kernel-payload.tar.gz"
echo "==> Kernel payload ready: $KVER"
