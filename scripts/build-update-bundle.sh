#!/usr/bin/env bash
set -euo pipefail

# Packages the in-place OTA update bundle (armada-nabu-update.tar.gz + .sha256)
# for existing Armada OS Xiaomi Pad 5 installations.

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT_DIR="${1:-$REPO_ROOT/output}"
VERSION="${2:-$(date -u +"%Y.%m.%d")}"

test -f "$REPO_ROOT/build/kernel/nabu-kernel-payload.tar.gz"
test -f "$REPO_ROOT/build/kernel/kernel-release.txt"
test -d "$REPO_ROOT/system_files"

mkdir -p "$OUT_DIR"

# Keep /usr/bin/armada-nabu-update in sync with scripts/update-armada-nabu.sh
cp -f "$REPO_ROOT/scripts/update-armada-nabu.sh" "$REPO_ROOT/system_files/usr/bin/armada-nabu-update"
chmod 0755 "$REPO_ROOT/scripts/update-armada-nabu.sh" "$REPO_ROOT/system_files/usr/bin/armada-nabu-update"

STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT

mkdir -p "$STAGE/kernel" "$STAGE/system_files"
cp -f "$REPO_ROOT/build/kernel/nabu-kernel-payload.tar.gz" "$STAGE/kernel/"
cp -f "$REPO_ROOT/build/kernel/kernel-release.txt" "$STAGE/kernel/"
cp -a "$REPO_ROOT/system_files/." "$STAGE/system_files/"
find "$STAGE/system_files" -name '__pycache__' -type d -exec rm -rf {} + 2>/dev/null || true
find "$STAGE/system_files" -name '.DS_Store' -delete 2>/dev/null || true
cp -f "$REPO_ROOT/scripts/update-armada-nabu.sh" "$STAGE/update-armada-nabu.sh"
chmod 0755 "$STAGE/update-armada-nabu.sh"
printf '%s\n' "$VERSION" > "$STAGE/VERSION"

BUNDLE="$OUT_DIR/armada-nabu-update.tar.gz"
if tar --version 2>/dev/null | grep -qi gnu; then
    COPYFILE_DISABLE=1 tar --owner=0 --group=0 -C "$STAGE" -czf "$BUNDLE" .
else
    COPYFILE_DISABLE=1 tar --uid 0 --gid 0 --uname root --gname root -C "$STAGE" -czf "$BUNDLE" .
fi

if command -v sha256sum >/dev/null 2>&1; then
    (cd "$OUT_DIR" && sha256sum "$(basename "$BUNDLE")" > "$(basename "$BUNDLE").sha256")
else
    (cd "$OUT_DIR" && shasum -a 256 "$(basename "$BUNDLE")" > "$(basename "$BUNDLE").sha256")
fi

echo "==> Built OTA update bundle:"
ls -lh "$BUNDLE" "${BUNDLE}.sha256"
cat "${BUNDLE}.sha256"
