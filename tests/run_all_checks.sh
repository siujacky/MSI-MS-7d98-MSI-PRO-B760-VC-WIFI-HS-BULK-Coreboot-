#!/usr/bin/env bash
# Master 5-Layer Verification Runner
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ROM="${1:-$ROOT/coreboot/build/coreboot.rom}"
LOG="${2:-$ROOT/release/build.log}"
REPORT="${3:-$ROOT/release/verify_rom_report.md}"

echo "================================================================"
echo "LAYER 1 & 2: Build Log + 100+ Binary ROM & ELF Structural Audit"
echo "================================================================"
python3 "$ROOT/tests/verify_rom.py" "$ROM" --log "$LOG" --report "$REPORT"

echo ""
echo "================================================================"
echo "LAYER 3: Compiled ELF gpio_table vs Live Hardware pinctrl Audit"
echo "================================================================"
python3 "$ROOT/tests/verify_gpio_live.py"

echo ""
echo "================================================================"
echo "LAYER 4: Host C Unit Test Suite (mem_options, mem_recovery, peg)"
echo "================================================================"
bash "$ROOT/tests/run_unit_tests.sh"

echo ""
echo "================================================================"
echo "LAYER 5: Bootblock Disassembly, QEMU x86 Execution & Splicer"
echo "================================================================"
python3 "$ROOT/tests/verify_emulation_and_splice.py" "$ROM"

echo ""
echo "ALL 5 VERIFICATION LAYERS PASSED WITH 0 ERRORS!"
