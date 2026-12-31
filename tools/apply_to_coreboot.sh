#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Overlay MS-7D98 PRO B760-VC WIFI HS BULK (DDR5) sources, SoC/EDK2 patches,
# and defconfigs onto an upstream coreboot checkout (tested on commit 7181b895ca).
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CB_DIR="${1:-$REPO_ROOT/coreboot}"
UPSTREAM_BASE="7181b895ca"

if [ ! -d "$CB_DIR/src/mainboard/msi" ]; then
	echo "Cloning upstream coreboot into $CB_DIR ..."
	git clone https://review.coreboot.org/coreboot.git "$CB_DIR"
	git -C "$CB_DIR" checkout "$UPSTREAM_BASE"
	git -C "$CB_DIR" submodule update --init --checkout
fi

echo "[1/4] Applying coreboot SoC/driver/payload integration patch ..."
git -C "$CB_DIR" apply --check "$REPO_ROOT/patches/coreboot/0001-ms7d98-soc-and-payload-integration.patch"
git -C "$CB_DIR" apply "$REPO_ROOT/patches/coreboot/0001-ms7d98-soc-and-payload-integration.patch"

echo "[2/4] Overlaying clean-room src/mainboard/msi/ms7d98/ sources ..."
rm -rf "$CB_DIR/src/mainboard/msi/ms7d98"
mkdir -p "$CB_DIR/src/mainboard/msi/ms7d98"
cp -a "$REPO_ROOT/src/mainboard/msi/ms7d98/." "$CB_DIR/src/mainboard/msi/ms7d98/"
if [ -f "$REPO_ROOT/blobs/vbt.bin" ]; then
	cp -f "$REPO_ROOT/blobs/vbt.bin" "$CB_DIR/src/mainboard/msi/ms7d98/data.vbt"
fi

echo "[3/4] Installing EDK2 UefiPayloadPkg & LvglPkg patch queue ..."
mkdir -p "$CB_DIR/payloads/external/edk2/patches/lvgl"
cp -f "$REPO_ROOT/patches/edk2/0001-UefiPayloadPkg-auto-serial-and-gop-wc.patch" \
	"$CB_DIR/payloads/external/edk2/patches/"
cp -f "$REPO_ROOT/patches/edk2/lvgl/0001-LvglDisplayEngineDxe-serial-text-fallback.patch" \
	"$CB_DIR/payloads/external/edk2/patches/lvgl/"

echo "[4/4] Installing v11 production defconfig ..."
mkdir -p "$CB_DIR/configs/ten_versions"
cp -f "$REPO_ROOT/configs/config.msi_ms7d98_b760_vc_ddr5" "$CB_DIR/configs/"
cp -f "$REPO_ROOT/configs/ten_versions/"defconfig.* "$CB_DIR/configs/ten_versions/"
cp -f "$REPO_ROOT/configs/config.msi_ms7d98_b760_vc_ddr5" "$CB_DIR/.config"

echo "Done! Next: run 'make olddefconfig && make -j\$(nproc)' inside $CB_DIR"
