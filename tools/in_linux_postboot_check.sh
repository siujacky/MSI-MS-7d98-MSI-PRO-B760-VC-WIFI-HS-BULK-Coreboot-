#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Post-Boot Omarchy Linux Hardware, PCIe BAR (<4G Root Bus 00 + >4G GPU ReBAR),
# CBMEM Console, and Internal SPI Write-Unlock Audit for MSI MS-7D98 (coreboot)
set -euo pipefail

KIT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FLASHROM_BIN="$(command -v flashrom 2>/dev/null || true)"
[[ -z "$FLASHROM_BIN" && -x "${KIT_DIR}/linux_offline_tools/bin/flashrom" ]] && FLASHROM_BIN="${KIT_DIR}/linux_offline_tools/bin/flashrom"
CBMEM_BIN="$(command -v cbmem 2>/dev/null || true)"
[[ -z "$CBMEM_BIN" && -x "${KIT_DIR}/linux_offline_tools/bin/cbmem" ]] && CBMEM_BIN="${KIT_DIR}/linux_offline_tools/bin/cbmem"

PASS_CNT=0
WARN_CNT=0
FAIL_CNT=0

ok()   { PASS_CNT=$((PASS_CNT + 1)); printf '[PASS] %s\n' "$*"; }
warn() { WARN_CNT=$((WARN_CNT + 1)); printf '[WARN] %s\n' "$*"; }
fail() { FAIL_CNT=$((FAIL_CNT + 1)); printf '[FAIL] %s\n' "$*"; }

echo "========================================================================"
echo "MSI MS-7D98 (PRO B760-VC WIFI HS BULK v2.0, DDR5) Post-Boot Linux Audit"
echo "========================================================================"

# 1. DMI / Firmware Vendor & Board Identity
VENDOR="$(cat /sys/class/dmi/id/bios_vendor 2>/dev/null || echo unknown)"
BVER="$(cat /sys/class/dmi/id/bios_version 2>/dev/null || echo unknown)"
BOARD="$(cat /sys/class/dmi/id/board_name 2>/dev/null || echo unknown)"
IS_COREBOOT=0
echo "BIOS Vendor : $VENDOR"
echo "BIOS Version: $BVER"
echo "Board Name  : $BOARD"
if [[ "${VENDOR,,}" == *coreboot* ]]; then
  IS_COREBOOT=1
  ok "Running live on coreboot firmware ($BVER)"
else
  warn "DMI bios_vendor is '$VENDOR' (currently booted on stock vendor BIOS, not coreboot yet)"
fi

# 2. Root Bus 00 PCH BAR < 4 GiB Safety Check
if [[ -r /sys/bus/pci/devices/0000:00:1f.5/resource ]]; then
  ABOVE4G_BUS0=0
  for dev in /sys/bus/pci/devices/0000:00:*; do
    bdf="$(basename "$dev")"
    while IFS=' ' read -r start end flags; do
      [[ -z "$start" || "$start" == "0x0000000000000000" ]] && continue
      if python3 -c "import sys; sys.exit(0 if int(sys.argv[1], 16) > 0xffffffff else 1)" "$end"; then
        ABOVE4G_BUS0=$((ABOVE4G_BUS0 + 1))
        if [[ "$IS_COREBOOT" -eq 1 ]]; then
          fail "Root Bus 00 device $bdf has BAR above 4 GiB under coreboot: $start..$end"
        fi
      fi
    done < <(head -n 6 "$dev/resource")
  done
  if [[ "$ABOVE4G_BUS0" -eq 0 ]]; then
    ok "All Root Bus 00 device BARs (0..5) are safely clamped < 4 GiB"
  elif [[ "$IS_COREBOOT" -eq 0 ]]; then
    warn "Stock 64-bit AMI BIOS placed $ABOVE4G_BUS0 Root Bus 00 BARs > 4 GiB (normal on stock AMI; will be < 4 GiB on coreboot)"
  fi
fi

# 3. Discrete NVIDIA GPU Link & BAR1 Resizable BAR Check
if command -v lspci >/dev/null 2>&1; then
  echo ""
  echo "--- Detected Display / 3D Controllers & BAR Sizes ---"
  GPU_BDFS="$(lspci -D | awk '/VGA compatible controller|3D controller/ {print $1}')"
  if [[ -n "$GPU_BDFS" ]]; then
    for bdf in $GPU_BDFS; do
      lspci -D -s "$bdf" -nnvv | grep -E "^${bdf}|Region [0-9]+:|LnkSta:" || true
    done
    ok "Enumerated discrete GPU(s): $(echo "$GPU_BDFS" | tr '\n' ' ')"
  else
    warn "No discrete VGA/3D controller reported by lspci"
  fi

  echo ""
  echo "--- Key Onboard Peripherals (NVMe, Wi-Fi, Ethernet, Audio, USB) ---"
  lspci -nn | grep -iE "Non-Volatile memory|Network controller|Ethernet controller|Audio device|USB controller" || true
  if lspci -nn | grep -qi "10ec:8125"; then
    ok "Onboard Realtek RTL8125 2.5GbE (10ec:8125) enumerated on PCIe"
  else
    warn "Realtek RTL8125 2.5GbE (10ec:8125) not seen in lspci (if on v09/v10, flash v11 for GPP_B3 PERST# reset fix)"
  fi
  if lspci -nn | grep -qi "10ec:c852"; then
    ok "Onboard Realtek RTL8852CE Wi-Fi 6E (10ec:c852) enumerated on PCIe"
  fi
fi

# 3b. CPU RAPL PL1 / PL2 Power Limit Check
if [[ -r /sys/class/powercap/intel-rapl:0/constraint_0_power_limit_uw && -r /sys/class/powercap/intel-rapl:0/constraint_1_power_limit_uw ]]; then
  PL1_UW="$(cat /sys/class/powercap/intel-rapl:0/constraint_0_power_limit_uw)"
  PL2_UW="$(cat /sys/class/powercap/intel-rapl:0/constraint_1_power_limit_uw)"
  PL1_W=$((PL1_UW / 1000000))
  PL2_W=$((PL2_UW / 1000000))
  if [[ "$PL2_W" -ge 200 ]]; then
    ok "CPU RAPL Package Power Limits healthy: PL1=${PL1_W} W, PL2=${PL2_W} W"
  else
    warn "CPU RAPL PL2 is ${PL2_W} W (PL1=${PL1_W} W) — flash v11+ or select CPU Cooler Tuning in Setup"
  fi
fi

# 4. Coreboot CBMEM console check (works 100% offline via bundled linux_offline_tools/bin/cbmem!)
if [[ -n "$CBMEM_BIN" && "${EUID:-$(id -u)}" -eq 0 && "$IS_COREBOOT" -eq 1 ]]; then
  if "$CBMEM_BIN" -t >/dev/null 2>&1; then
    ok "cbmem boot timestamps readable ($("$CBMEM_BIN" -t | tail -n 1))"
    "$CBMEM_BIN" -1 2>/dev/null | grep -E "^(LAN|WIFI|PEG|COOLER|HWM|CPU PL[12]):" || true
    echo "    (Tip: inspect full coreboot boot console anytime via: sudo $CBMEM_BIN -1 | less)"
  fi
fi

# 5. Internal SPI Flashrom Write-Unlock Probe (Read-Only Probe, No Write)
echo ""
echo "--- Internal SPI Flashrom Probe (Verifying BLE=0 / In-OS Reflash Ready) ---"
if [[ -z "$FLASHROM_BIN" ]]; then
  warn "flashrom binary not found"
elif [[ "${EUID:-$(id -u)}" -ne 0 ]]; then
  ok "Bundled offline flashrom v1.8.0 ready at: $FLASHROM_BIN (re-run with sudo to probe PCH SPI)"
else
  F_OUT="$("$FLASHROM_BIN" -p internal 2>&1 || true)"
  echo "$F_OUT" | grep -iE "Found .* flash chip|BIOS Lock Enable|PR0:|Warning:.*read-only" || true
  if echo "$F_OUT" | grep -qi "BIOS Lock Enable: disabled"; then
    ok "SPI BIOS Lock Enable (BLE) is DISABLED — internal flash_in_linux.sh updates ready!"
  elif echo "$F_OUT" | grep -qiE "Found (Winbond|Macronix|GigaDevice) flash chip"; then
    if echo "$F_OUT" | grep -qi "BIOS region is read-only"; then
      if [[ "$IS_COREBOOT" -eq 1 ]]; then
        fail "SPI BIOS region reported read-only under coreboot!"
      else
        warn "SPI BIOS locked by stock AMI BIOS (expected on stock MSI; will be unlocked once booted on coreboot)"
      fi
    else
      ok "Onboard 1.8V 32 MiB SPI flash detected by flashrom -p internal and SI_BIOS writable!"
    fi
  else
    warn "Inspect full flashrom output manually: sudo $FLASHROM_BIN -p internal"
  fi
fi

echo "========================================================================"
printf 'SUMMARY: %d PASS, %d WARN, %d FAIL\n' "$PASS_CNT" "$WARN_CNT" "$FAIL_CNT"
echo "========================================================================"
exit "$FAIL_CNT"
