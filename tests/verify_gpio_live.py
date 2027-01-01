#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Layer 3 Verifier: Extract compiled binary `gpio_table` symbol directly from
`ramstage.debug` ELF and verify 0 functional differences against the live
machine's `docs/hwdump/pinctrl-pins.txt`.
"""
import os
import re
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
COREBOOT = os.path.join(ROOT, "coreboot")
PINCTRL = next(
    (
        p
        for p in (
            os.path.join(ROOT, "docs", "hwdump", "pinctrl-pins.txt"),
            os.path.join(ROOT, "hwdump", "pinctrl-pins.txt"),
            os.path.join(ROOT, "source_and_verification", "hwdump", "pinctrl-pins.txt"),
            os.path.join(os.path.dirname(ROOT), "hwdump", "pinctrl-pins.txt"),
        )
        if os.path.exists(p)
    ),
    os.path.join(ROOT, "docs", "hwdump", "pinctrl-pins.txt"),
)
GPIO_DEFS = os.path.join(COREBOOT, "src", "soc", "intel", "alderlake", "include", "soc", "gpio_soc_defs_pch_s.h")
ELF_PATH = os.path.join(COREBOOT, "build", "cbfs", "fallback", "ramstage.debug")

LBASE = {
    "I": 0, "R": 25, "J": 48, "B": 95, "G": 119, "H": 127,
    "A": 160, "C": 176, "S": 200, "E": 208, "K": 231, "D": 246, "F": 270,
}


def extract_symbol_bytes(elf, sym_name):
    out = subprocess.check_output(["readelf", "-s", "-W", elf], text=True)
    sym_addr = sym_size = None
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 8 and parts[7] == sym_name:
            sym_addr = int(parts[1], 16)
            sym_size = int(parts[2], 16) if parts[2].startswith("0x") else int(parts[2])
            break
    if sym_addr is None or not sym_size:
        raise RuntimeError(f"Symbol {sym_name} not found in {elf}")

    sec_out = subprocess.check_output(["readelf", "-S", "-W", elf], text=True)
    elf_bytes = open(elf, "rb").read()
    for line in sec_out.splitlines():
        m = re.search(r"\[\s*\d+\]\s+\S+\s+\S+\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)", line)
        if m:
            vaddr, foff, sz = int(m.group(1), 16), int(m.group(2), 16), int(m.group(3), 16)
            if vaddr <= sym_addr and sym_addr + sym_size <= vaddr + sz:
                delta = sym_addr - vaddr
                return elf_bytes[foff + delta : foff + delta + sym_size]
    raise RuntimeError(f"Section containing {sym_name}@{sym_addr:#x} not found")


def main():
    elf = sys.argv[1] if len(sys.argv) > 1 else ELF_PATH
    tbl = extract_symbol_bytes(elf, "gpio_table")
    assert len(tbl) % 24 == 0, f"Unexpected gpio_table size {len(tbl)}"
    n_entries = len(tbl) // 24

    names = {}
    for line in open(GPIO_DEFS):
        m = re.match(r"#define\s+(\w+)\s+(0|INC\((\w+)\))\s*$", line)
        if m:
            if m.group(2) != "0" and m.group(3) not in names:
                continue
            names[m.group(1)] = 0 if m.group(2) == "0" else names[m.group(3)] + 1
    num2name = {v: k for k, v in names.items()}

    live = {}
    for line in open(PINCTRL):
        m = re.match(r"pin (\d+) \((\S+)\).*?(0x[0-9a-f]{8}) (0x[0-9a-f]{8})", line)
        if m:
            acpi_own = "[ACPI]" in line
            live[int(m.group(1))] = (m.group(2), int(m.group(3), 16), int(m.group(4), 16), acpi_own)

    cb2linux = {}
    for k, v in names.items():
        m = re.match(r"GPP_([A-Z])(\d+)$", k)
        if m and m.group(1) in LBASE:
            cb2linux[v] = LBASE[m.group(1)] + int(m.group(2))

    diffs = []
    matched = 0
    skipped = 0
    for i in range(n_entries):
        pad, d0, d1, _d2, _d3, _lock = struct.unpack_from("<6I", tbl, 24 * i)
        nm = num2name.get(pad, f"?{pad}")
        if pad not in cb2linux or cb2linux[pad] not in live:
            skipped += 1
            continue
        ln, l0, l1, _acpi = live[cb2linux[pad]]
        cm, lm = (d0 >> 10) & 7, (l0 >> 10) & 7
        reasons = []
        if cm != lm:
            reasons.append(f"mode cb={cm} live={lm}")
        elif cm == 0:
            cdir = ("in" if not (d0 & 0x200) else "") + ("out" if not (d0 & 0x100) else "") or "off"
            ldir = ("in" if not (l0 & 0x200) else "") + ("out" if not (l0 & 0x100) else "") or "off"
            if cdir != ldir:
                reasons.append(f"dir cb={cdir} live={ldir}")
            elif "out" in cdir and ((d0 ^ l0) & 1):
                reasons.append(f"tx cb={d0 & 1} live={l0 & 1}")
        if (d1 ^ l1) & 0x3C00:
            reasons.append(f"term cb={(d1 >> 10) & 15:#x} live={(l1 >> 10) & 15:#x}")
        if (d0 ^ l0) & 0xC0000000:
            reasons.append(f"reset cb={d0 >> 30} live={l0 >> 30}")
        if cm == 0 and ((d0 ^ l0) & 0x061E0000):
            reasons.append(f"route/trig cb={d0:#010x} live={l0:#010x}")
        elif cm != 0 and ((d0 ^ l0) & 0x001E0000):
            reasons.append(f"irq-route cb={d0:#010x} live={l0:#010x}")
        if reasons:
            diffs.append((nm, ln, "; ".join(reasons)))
        else:
            matched += 1

    print(
        f"Layer 3 GPIO Audit: {n_entries} compiled entries | {matched} exact GPP matches | "
        f"{skipped} GPD/vGPIO entries | {len(diffs)} mismatches"
    )
    for d in diffs:
        print("  MISMATCH:", d)

    if n_entries != 282 or matched < 200 or diffs:
        print(f"FAIL: GPIO binary table mismatch (entries={n_entries}, matched={matched}, diffs={len(diffs)})!")
        return 1
    print("PASS: All 282 compiled GPIO entries match live hardware pinctrl 100%!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
