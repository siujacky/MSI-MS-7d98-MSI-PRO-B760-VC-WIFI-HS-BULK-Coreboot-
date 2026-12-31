#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# ==============================================================================
# XGecu T48 (TL866-3G) Safe Backup-Then-Flash Script
# Target Board: MSI PRO B760-VC WIFI HS BULK (MS-7D98 Rev 2.0, DDR5)
# Target SPI Chip: Winbond W25Q256JWFQ (32 MiB / 33,554,432 bytes, 1.8V ONLY!)
# ==============================================================================
set -euo pipefail

KIT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BACKUP_DIR="${KIT_DIR}/backups"
DEFAULT_COREBOOT="${KIT_DIR}/firmware/ten_versions/v01-safest-linux-bringup-spliced.rom"
FULL_C70_COREBOOT="${KIT_DIR}/firmware/coreboot-ms7d98-pro-b760-vc-wifi-ddr5.rom"
PREBUILT_BOARD_ROM="${KIT_DIR}/firmware/ms7d98-coreboot-for-this-board.rom"
UNLOCKED_COREBOOT="${KIT_DIR}/firmware/coreboot-ms7d98-pro-b760-vc-wifi-ddr5-ifd-unlocked.rom"
LIVE_REF_BIOS="${KIT_DIR}/reference_stock_backup/current-stock-c31-bios-16m.bin"
EXPECTED_SIZE=33554432

MODE="splice"          # splice | prebuilt | full-c70 | full-unlocked | backup-only | rollback
CUSTOM_IMAGE=""
VERSION_ID=""
ROLLBACK_IMAGE=""
CHIP_PROFILE=""
ASSUME_YES=0
MINIPRO_BIN="${MINIPRO_BIN:-minipro}"

usage() {
  cat <<'EOF'
Usage:
  ./flash_t48.sh [OPTIONS]

Modes (every mode except --rollback performs a mandatory 2x verified backup first):
  (default: --splice)     Read physical chip TWICE, verify bit-for-bit match + IFD,
                          splice coreboot SI_BIOS (0x1000000..0x1ffffff) onto YOUR
                          chip's exact 0x0000000..0x0ffffff (SI_DESC + SI_ME), flash
                          to W25Q256JWFQ, and verify full 32 MiB post-flash readback.
  --backup-only           Only perform the 1.8V safety check + 2x 32 MiB chip backup
                          + validation (and prepare spliced ROM if stock), NO WRITE.
  --prebuilt              Backup 2x first, then flash firmware/ms7d98-coreboot-for-this-board.rom (v01 safest bring-up).
  --version <v01..v12>    Backup 2x first, then splice/flash a specific profile from firmware/ten_versions/ (e.g. v01, v02, v11, v12).
  --full-c70              Backup 2x first, then flash firmware/coreboot-ms7d98-pro-b760-vc-wifi-ddr5.rom
                          (stock C.70 IFD + CSME 16.1.42.2872 + v09 coreboot SI_BIOS).
  --full-unlocked         Backup 2x first, then flash firmware/coreboot-ms7d98-pro-b760-vc-wifi-ddr5-ifd-unlocked.rom
                          (unlocked IFD FLMSTR1=0xffffffff + CSME 16.1.42.2872 + coreboot).
  --image <file.rom>      Backup 2x first, then flash a specific 32 MiB ROM file.
  --rollback <dump.bin>   Restore a 32 MiB stock backup image to the chip and verify
                          independent post-write readback.

Options:
  --chip <profile>        Explicit minipro 1.8V chip profile (e.g. "W25Q256JW@SOIC8").
                          Refuses any non-1.8V (JV/FV/BV) profile!
  --yes, -y               Non-interactive confirmation for automated/AI execution.
  --help, -h              Show this help message.
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --splice)         MODE="splice"; shift ;;
    --backup-only)    MODE="backup-only"; shift ;;
    --prebuilt)       MODE="prebuilt"; shift ;;
    --full-c70)       MODE="full-c70"; shift ;;
    --full-unlocked)  MODE="full-unlocked"; shift ;;
    --version)        MODE="splice"; VERSION_ID="${2:-}"; shift 2 ;;
    --image)          MODE="custom"; CUSTOM_IMAGE="${2:-}"; shift 2 ;;
    --rollback)       MODE="rollback"; ROLLBACK_IMAGE="${2:-}"; shift 2 ;;
    --chip)           CHIP_PROFILE="${2:-}"; shift 2 ;;
    --yes|-y)         ASSUME_YES=1; shift ;;
    --help|-h)        usage; exit 0 ;;
    *) echo "ERROR: Unknown argument: $1" >&2; usage; exit 2 ;;
  esac
done

log()  { printf '\n[T48] %s\n' "$*"; }
warn() { printf '[WARN] %s\n' "$*" >&2; }
die()  { printf '\n[FATAL] %s\n' "$*" >&2; exit 1; }

sha256_file() {
  sha256sum "$1" | awk '{print $1}'
}

validate_32m_ifd_image() {
  local img="$1"
  local label="$2"
  [[ -f "$img" ]] || die "$label not found: $img"
  python3 -I - "$img" "$label" <<'PY'
import struct, sys

path, label = sys.argv[1], sys.argv[2]
data = open(path, "rb").read()
if len(data) != 0x2000000:
    raise SystemExit(f"[FATAL] {label} ({path}) is {len(data)} bytes, expected 33,554,432 (32 MiB).")
if data.count(b"\xff") == len(data) or data.count(b"\x00") == len(data):
    raise SystemExit(f"[FATAL] {label} ({path}) is completely blank (all 0xFF or all 0x00) — check clip/JTPM1 contact!")
sig = struct.unpack_from("<I", data, 0x10)[0]
if sig != 0x0FF0A55A:
    raise SystemExit(f"[FATAL] {label} ({path}) missing Intel Flash Descriptor signature 0x0FF0A55A at 0x10 (got {sig:#010x}).")
flmap0 = struct.unpack_from("<I", data, 0x14)[0]
frba = ((flmap0 >> 16) & 0xFF) << 4
flreg1 = struct.unpack_from("<I", data, frba + 4)[0]
bios_base = (flreg1 & 0x7FFF) << 12
bios_lim = ((flreg1 >> 16) & 0x7FFF) << 12 | 0xFFF
if (bios_base, bios_lim) != (0x1000000, 0x1FFFFFF):
    raise SystemExit(f"[FATAL] {label} BIOS region is {bios_base:#x}..{bios_lim:#x}, expected 0x1000000..0x1ffffff.")
PY
}

enforce_1v8_chip_guard() {
  local prof="$1"
  local upper="${prof^^}"
  # STRICT 1.8V GUARD: Winbond "JW" = 1.8V, Macronix "25U256" = 1.8V.
  # "JV", "FV", "BV", "DV", "25L256" = 3.3V (DESTROYS CHIP!).
  if [[ "$upper" != *W25Q256JW* && "$upper" != *25Q256JW* && "$upper" != *MX25U256* ]]; then
    die "SAFETY BLOCK: Refusing chip profile '$prof'! The onboard SPI NOR is strictly 1.8V (W25Q256JW / MX25U25635F). NEVER select a 3.3V (JV/FV/BV/25L) profile!"
  fi
}

detect_minipro_and_chip() {
  if ! command -v "$MINIPRO_BIN" >/dev/null 2>&1; then
    cat >&2 <<'EOF'
[FATAL] 'minipro' command not found!
Install open-source minipro (v0.7+ with XGecu T48 support) first:
  git clone https://gitlab.com/DavidGriffith/minipro.git
  cd minipro && make -j4 && sudo make install
  sudo udevadm control --reload-rules && sudo udevadm trigger
EOF
    exit 1
  fi

  if command -v lsusb >/dev/null 2>&1; then
    if lsusb | grep -qi "a466:0a53"; then
      log "Detected XGecu T48 on USB (VID:PID a466:0a53)."
    else
      warn "XGecu T48 (USB a466:0a53) not visible in 'lsusb' — continuing to let minipro probe directly."
    fi
  fi

  if [[ -n "$CHIP_PROFILE" ]]; then
    enforce_1v8_chip_guard "$CHIP_PROFILE"
  else
    local list_out
    list_out="$("$MINIPRO_BIN" -L W25Q256JW 2>/dev/null || true)"
    for cand in \
      "W25Q256JW@SOIC8" \
      "W25Q256JW @SOIC8" \
      "W25Q256JWFQ@SOIC8" \
      "W25Q256JW@WSON8" \
      "W25Q256JW @WSON8"; do
      if printf '%s\n' "$list_out" | grep -Fxq "$cand"; then
        CHIP_PROFILE="$cand"
        break
      fi
    done
    if [[ -z "$CHIP_PROFILE" ]]; then
      CHIP_PROFILE="$(printf '%s\n' "$list_out" | grep -i '25Q256JW' | grep -vi 'DTR' | head -n 1 || true)"
    fi
    [[ -n "$CHIP_PROFILE" ]] || die "Could not auto-find W25Q256JW in '$MINIPRO_BIN -L W25Q256JW'. Ensure minipro v0.7+ with T48 database is installed, or pass --chip 'W25Q256JW@SOIC8'."
    enforce_1v8_chip_guard "$CHIP_PROFILE"
  fi

  local dev_info
  dev_info="$("$MINIPRO_BIN" -d "$CHIP_PROFILE" 2>&1 || true)"
  if [[ -n "$dev_info" ]]; then
    if ! printf '%s\n' "$dev_info" | grep -qE "0x2000000|33554432|32768 KiB|256M"; then
      warn "minipro -d output: $dev_info"
      die "Chip profile '$CHIP_PROFILE' did not report 32 MiB (0x2000000) capacity!"
    fi
    if printf '%s\n' "$dev_info" | grep -qiE "3\.3V|3\.30V|3\.6V"; then
      die "SAFETY BLOCK: '$CHIP_PROFILE' reports 3.3V in minipro -d! Aborting immediately!"
    fi
  fi

  log "Using verified 1.8V T48 chip profile: '$CHIP_PROFILE'"
}

# ------------------------------------------------------------------------------
# Main Execution Flow
# ------------------------------------------------------------------------------
mkdir -p "$BACKUP_DIR"
TS="$(date -u +%Y%m%dT%H%M%SZ)"

log "Step 0: Verifying kit integrity & programmer profile..."
detect_minipro_and_chip

if [[ "$MODE" == "rollback" ]]; then
  [[ -n "$ROLLBACK_IMAGE" ]] || die "--rollback requires a 32 MiB backup file path."
  validate_32m_ifd_image "$ROLLBACK_IMAGE" "Rollback image"
  RB_HASH="$(sha256_file "$ROLLBACK_IMAGE")"
  log "Rollback image verified (32 MiB, valid IFD): $ROLLBACK_IMAGE"
  echo "  SHA-256: $RB_HASH"

  PRE_RB="${BACKUP_DIR}/pre_rollback_chip_state_${TS}.bin"
  log "Reading current chip state before rollback -> $PRE_RB"
  "$MINIPRO_BIN" -p "$CHIP_PROFILE" -r "$PRE_RB"
  echo "  Pre-rollback chip SHA-256: $(sha256_file "$PRE_RB")"

  if [[ "$ASSUME_YES" -ne 1 && -t 0 ]]; then
    read -r -p "Proceed with writing rollback image to W25Q256JWFQ? [y/N] " ans
    [[ "${ans,,}" == "y" || "${ans,,}" == "yes" ]] || die "Aborted by user."
  fi

  log "Writing rollback image to chip..."
  "$MINIPRO_BIN" -p "$CHIP_PROFILE" -w "$ROLLBACK_IMAGE"

  POST_RB="${BACKUP_DIR}/post_rollback_verify_${TS}.bin"
  log "Performing independent full 32 MiB readback verification -> $POST_RB"
  "$MINIPRO_BIN" -p "$CHIP_PROFILE" -r "$POST_RB"
  POST_HASH="$(sha256_file "$POST_RB")"
  [[ "$POST_HASH" == "$RB_HASH" ]] || die "POST-ROLLBACK READBACK MISMATCH! Expected $RB_HASH, got $POST_HASH. DO NOT DISCONNECT CLIP — re-seat and retry!"
  log "ROLLBACK COMPLETE & 100% BIT-FOR-BIT VERIFIED ($POST_HASH)!"
  exit 0
fi

# Resolve --version <v01..v12> if requested
if [[ -n "$VERSION_ID" ]]; then
  MATCHED_ROM="$(ls "${KIT_DIR}/firmware/ten_versions/${VERSION_ID}-"*-spliced.rom 2>/dev/null | head -n 1 || true)"
  [[ -n "$MATCHED_ROM" && -f "$MATCHED_ROM" ]] || die "Unknown --version '$VERSION_ID' (expected v01..v12 in firmware/ten_versions/)."
  DEFAULT_COREBOOT="$MATCHED_ROM"
  log "Selected profile $VERSION_ID -> $(basename "$DEFAULT_COREBOOT")"
fi

# Validate bundled coreboot ROM before touching hardware
case "$MODE" in
  splice|backup-only) validate_32m_ifd_image "$DEFAULT_COREBOOT" "Bundled coreboot ROM" ;;
  prebuilt)           validate_32m_ifd_image "$PREBUILT_BOARD_ROM" "Prebuilt board coreboot ROM" ;;
  full-c70)           validate_32m_ifd_image "$FULL_C70_COREBOOT" "Full C.70 coreboot ROM" ;;
  full-unlocked)      validate_32m_ifd_image "$UNLOCKED_COREBOOT" "Full unlocked-IFD coreboot ROM" ;;
  custom)             validate_32m_ifd_image "$CUSTOM_IMAGE" "Custom ROM" ;;
esac

DUMP1="${BACKUP_DIR}/t48_stock_backup_1_${TS}.bin"
DUMP2="${BACKUP_DIR}/t48_stock_backup_2_${TS}.bin"

log "Step 1/4: Reading physical W25Q256JWFQ (Pass 1 of 2) -> $DUMP1"
"$MINIPRO_BIN" -p "$CHIP_PROFILE" -r "$DUMP1"
validate_32m_ifd_image "$DUMP1" "T48 Read #1"
HASH1="$(sha256_file "$DUMP1")"
echo "  Read #1 SHA-256: $HASH1"

log "Step 2/4: Reading physical W25Q256JWFQ (Pass 2 of 2) -> $DUMP2"
"$MINIPRO_BIN" -p "$CHIP_PROFILE" -r "$DUMP2"
validate_32m_ifd_image "$DUMP2" "T48 Read #2"
HASH2="$(sha256_file "$DUMP2")"
echo "  Read #2 SHA-256: $HASH2"

if [[ "$HASH1" != "$HASH2" ]]; then
  die "READ #1 AND READ #2 DIFFER ($HASH1 != $HASH2)! Fix JTPM1 / SOIC-8 clip contact and re-run. NOTHING WAS WRITTEN."
fi
log "Dual hardware backup verified 100% bit-for-bit identical! Rollback file saved at: $DUMP1"

# Determine target image to flash
TARGET_ROM=""
case "$MODE" in
  splice|backup-only)
    SPLICED_OUT="${BACKUP_DIR}/spliced_coreboot_to_flash_${TS}.rom"
    if python3 -I -c 'import sys; d=open(sys.argv[1],"rb").read(); sys.exit(0 if b"$MSESGN$E7D98IMS." in d[0x1000000:] else 1)' "$DUMP1"; then
      log "Stock MSI BIOS detected on chip — splicing coreboot SI_BIOS onto your chip's exact 0x0..0xffffff..."
      LIVE_ARGS=()
      if [[ -f "$LIVE_REF_BIOS" ]]; then
        if python3 -I "${KIT_DIR}/assemble_image.py" --coreboot "$DEFAULT_COREBOOT" --live-bios "$LIVE_REF_BIOS" --out "$SPLICED_OUT" "$DUMP1" "$DUMP2"; then
          LIVE_ARGS=("--live-bios" "$LIVE_REF_BIOS")
        else
          warn "Live Linux C.31 cross-check differed (BIOS may have been updated); splicing without --live-bios..."
          python3 -I "${KIT_DIR}/assemble_image.py" --coreboot "$DEFAULT_COREBOOT" --out "$SPLICED_OUT" "$DUMP1" "$DUMP2"
        fi
      else
        python3 -I "${KIT_DIR}/assemble_image.py" --coreboot "$DEFAULT_COREBOOT" --out "$SPLICED_OUT" "$DUMP1" "$DUMP2"
      fi
    else
      warn "Chip does not contain stock MSI marker (already running custom/coreboot firmware). Preserving chip 0x0..0xffffff + updating 0x1000000..0x1ffffff SI_BIOS..."
      python3 -I - "$DUMP1" "$DEFAULT_COREBOOT" "$SPLICED_OUT" <<'PY'
import sys
dump = open(sys.argv[1], "rb").read()
cb = open(sys.argv[2], "rb").read()
assert len(dump) == 0x2000000 and len(cb) == 0x2000000
out = dump[:0x1000000] + cb[0x1000000:]
open(sys.argv[3], "wb").write(out)
PY
    fi
    validate_32m_ifd_image "$SPLICED_OUT" "Spliced target ROM"
    TARGET_ROM="$SPLICED_OUT"
    ;;
  prebuilt)      TARGET_ROM="$PREBUILT_BOARD_ROM" ;;
  full-c70)      TARGET_ROM="$FULL_C70_COREBOOT" ;;
  full-unlocked) TARGET_ROM="$UNLOCKED_COREBOOT" ;;
  custom)        TARGET_ROM="$CUSTOM_IMAGE" ;;
esac

TARGET_HASH="$(sha256_file "$TARGET_ROM")"
log "Target 32 MiB firmware ready: $TARGET_ROM"
echo "  Target SHA-256: $TARGET_HASH"

if [[ "$MODE" == "backup-only" ]]; then
  log "Mode is --backup-only. Hardware chip was NOT modified. Backup & dry-run splice succeeded!"
  exit 0
fi

if [[ "$ASSUME_YES" -ne 1 && -t 0 ]]; then
  echo ""
  echo "READY TO FLASH Winbond W25Q256JWFQ (1.8V, 32 MiB):"
  echo "  Verified Backup : $DUMP1 ($HASH1)"
  echo "  Image to Write  : $TARGET_ROM ($TARGET_HASH)"
  read -r -p "Proceed with erase + write + readback verification? [y/N] " ans
  [[ "${ans,,}" == "y" || "${ans,,}" == "yes" ]] || die "Aborted by user before writing."
fi

log "Step 3/4: Erasing, writing, and verifying target ROM via XGecu T48..."
"$MINIPRO_BIN" -p "$CHIP_PROFILE" -w "$TARGET_ROM"

POST_VERIFY="${BACKUP_DIR}/post_flash_readback_${TS}.bin"
log "Step 4/4: Performing independent full 32 MiB post-flash readback -> $POST_VERIFY"
"$MINIPRO_BIN" -p "$CHIP_PROFILE" -r "$POST_VERIFY"
POST_HASH="$(sha256_file "$POST_VERIFY")"
echo "  Post-flash readback SHA-256: $POST_HASH"

if [[ "$POST_HASH" != "$TARGET_HASH" ]]; then
  die "POST-FLASH READBACK MISMATCH! Expected $TARGET_HASH, got $POST_HASH. DO NOT POWER ON MOTHERBOARD — check clip contact and re-run or run --rollback '$DUMP1'!"
fi

rm -f "$POST_VERIFY"
log "SUCCESS! Flash & independent 32 MiB readback verified 100% bit-for-bit ($POST_HASH)!"
echo "  1. Disconnect the T48 programmer cable from JTPM1 / U42 FIRST."
echo "  2. Reconnect AC power to the MS-7D98 motherboard."
echo "  3. First cold boot trains DDR5 memory for ~30-90 seconds (DRAM_LED lit; 1-2 auto-resets normal)."
echo "  4. Keep your verified rollback dump safe: $DUMP1"
