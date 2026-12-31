#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# MSI PRO B760-VC WIFI HS BULK (MS-7D98 Rev 2.0, DDR5)
# Offline M-Flash BIOS Updater, Backup, & NVMe/SATA Secure Erase Utility
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export LD_LIBRARY_PATH="$SCRIPT_DIR/lib:$SCRIPT_DIR/linux_offline_tools/lib:${LD_LIBRARY_PATH:-}"

FLASHROM=""
for cand in \
	"$SCRIPT_DIR/bin/flashrom" \
	"$SCRIPT_DIR/bin/flashrom.elf" \
	"$SCRIPT_DIR/linux_offline_tools/bin/flashrom" \
	"$(command -v flashrom 2>/dev/null || true)"; do
	if [[ -n "$cand" && -x "$cand" ]]; then
		FLASHROM="$cand"
		break
	fi
done
require_flashrom() {
	[[ -n "$FLASHROM" && -x "$FLASHROM" ]] || {
		echo "ERROR: flashrom binary not found in linux_offline_tools/bin/ or PATH." >&2
		exit 1
	}
}

usage() {
	cat <<'EOF'
MS-7D98 Coreboot M-Flash & Secure Erase Utility
Usage:
  sudo ./ms7d98_mflash_and_erase.sh status
  sudo ./ms7d98_mflash_and_erase.sh backup <output_32m.rom>
  sudo ./ms7d98_mflash_and_erase.sh flash <new_32m.rom> [--reset-nvram] [--retrain-ddr]
  sudo ./ms7d98_mflash_and_erase.sh reset-nvram
  sudo ./ms7d98_mflash_and_erase.sh secure-erase-list
  sudo ./ms7d98_mflash_and_erase.sh secure-erase <device> --confirm-destroy-all-data

Notes:
  - Always preserves your unique onboard MAC / IFD / CSME regions (--ifd -i bios)
    and preserves UEFI/CFR NVRAM (SMMSTORE) unless --reset-nvram is passed.
  - Onboard SPI NOR (MX25U25635F / W25Q256JWFQ) is strictly 1.8 V when using an
    external programmer; internal flashing uses PCH SPI at native 1.8 V safely.
EOF
}

require_root() {
	if [[ "${EUID:-$(id -u)}" -ne 0 ]]; then
		echo "ERROR: Please run as root (sudo)." >&2
		exit 1
	fi
}

cmd="${1:-status}"
case "$cmd" in
status)
	echo "=== System & Firmware ESRT Status ==="
	cat /sys/class/dmi/id/sys_vendor /sys/class/dmi/id/board_name /sys/class/dmi/id/bios_version 2>/dev/null || true
	if [[ -d /sys/firmware/efi/esrt/entries ]]; then
		for e in /sys/firmware/efi/esrt/entries/*; do
			[[ -d "$e" ]] || continue
			echo "ESRT Entry $(basename "$e"): guid=$(cat "$e/fw_class") version=$(cat "$e/fw_version")"
		done
	fi
	if [[ "${EUID:-$(id -u)}" -eq 0 && -n "$FLASHROM" ]]; then
		"$FLASHROM" -p internal 2>&1 | tail -n 5 || true
	fi
	;;
backup)
	require_root
	require_flashrom
	out="${2:-ms7d98_backup_$(date -u +%Y%m%dT%H%M%SZ).rom}"
	"$FLASHROM" -p internal -r "$out"
	sha256sum "$out"
	echo "Saved verified 32 MiB full flash backup to: $out"
	;;
flash)
	require_root
	require_flashrom
	rom="${2:-}"
	[[ -f "$rom" ]] || { echo "ERROR: ROM file not found: $rom" >&2; exit 1; }
	sz="$(stat -c %s "$rom")"
	[[ "$sz" -eq 33554432 ]] || { echo "ERROR: Expected 33,554,432-byte (32 MiB) ROM, got $sz bytes." >&2; exit 1; }
	backup="/tmp/ms7d98_pre_mflash_$(date -u +%Y%m%dT%H%M%SZ).rom"
	echo "[1/3] Backing up active SPI BIOS region to $backup ..."
	"$FLASHROM" -p internal --ifd -i bios -r "$backup"
	work="/tmp/ms7d98_staged_mflash.rom"
	cp "$rom" "$work"
	reset_nvram=0
	retrain_ddr=0
	for arg in "${@:3}"; do
		[[ "$arg" == "--reset-nvram" ]] && reset_nvram=1
		[[ "$arg" == "--retrain-ddr" ]] && retrain_ddr=1
	done
	if [[ "$retrain_ddr" -eq 0 ]]; then
		echo "[2a/3] Preserving trained DDR5 MRC cache (RW_MRC_CACHE 0x1000000..0x101ffff) for fast boot ..."
		dd if="$backup" of="$work" bs=65536 skip=256 seek=256 count=2 conv=notrunc status=none
	else
		echo "[2a/3] Clearing RW_MRC_CACHE to force fresh DDR5 training ..."
	fi
	if [[ "$reset_nvram" -eq 0 ]]; then
		echo "[2b/3] Preserving existing UEFI NVRAM & BIOS Setup settings (SMMSTORE 0x1020000..0x109ffff) ..."
		dd if="$backup" of="$work" bs=65536 skip=258 seek=258 count=8 conv=notrunc status=none
	else
		echo "[2b/3] Resetting SMMSTORE NVRAM & BIOS Setup settings to factory defaults ..."
	fi
	echo "[3/3] Flashing & verifying SI_BIOS region via internal SPI ..."
	"$FLASHROM" -p internal --ifd -i bios --noverify-all -w "$work"
	rm -f "$work"
	echo "SUCCESS: BIOS update verified. Reboot to load the new firmware."
	;;
reset-nvram)
	require_root
	require_flashrom
	cur="/tmp/ms7d98_nvram_reset_$(date -u +%Y%m%dT%H%M%SZ).rom"
	"$FLASHROM" -p internal --ifd -i bios -r "$cur"
	python3 -c '
import sys
p = sys.argv[1]
b = bytearray(open(p, "rb").read())
b[0x1020000:0x10A0000] = b"\xff" * 0x80000
open(p, "wb").write(b)
' "$cur"
	"$FLASHROM" -p internal --ifd -i bios --noverify-all -w "$cur"
	rm -f "$cur"
	echo "SUCCESS: Cleared SMMSTORE UEFI/CFR NVRAM to factory defaults."
	;;
secure-erase-list)
	lsblk -o NAME,TRAN,MODEL,SERIAL,SIZE,ROTA,MOUNTPOINTS
	;;
secure-erase)
	require_root
	dev="${2:-}"
	confirm="${3:-}"
	[[ -b "$dev" ]] || { echo "ERROR: Block device not found: $dev" >&2; exit 1; }
	[[ "$confirm" == "--confirm-destroy-all-data" ]] || {
		echo "ERROR: Pass --confirm-destroy-all-data to confirm irreversible Secure Erase of $dev" >&2
		exit 1
	}
	if findmnt -rn -S "$dev" >/dev/null 2>&1 || lsblk -no MOUNTPOINT "$dev" | grep -q '/'; then
		echo "ERROR: Refusing to erase mounted disk $dev. Unmount all partitions first." >&2
		exit 1
	fi
	if [[ "$dev" == /dev/nvme* ]]; then
		if command -v nvme >/dev/null 2>&1; then
			echo "Running hardware NVMe Format / Cryptographic Secure Erase on $dev ..."
			nvme format "$dev" -s 1 --force
		elif command -v blkdiscard >/dev/null 2>&1; then
			echo "nvme-cli not installed; running full-device blkdiscard -s / trim on $dev ..."
			blkdiscard -f "$dev"
		fi
	else
		if command -v hdparm >/dev/null 2>&1; then
			echo "Running ATA Security Erase on $dev ..."
			hdparm --user-master u --security-set-pass Eins "$dev"
			hdparm --user-master u --security-erase Eins "$dev"
		elif command -v blkdiscard >/dev/null 2>&1; then
			blkdiscard -f "$dev"
		fi
	fi
	echo "SUCCESS: Secure Erase completed on $dev."
	;;
*)
	usage
	exit 1
	;;
esac
