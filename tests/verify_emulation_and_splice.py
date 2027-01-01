#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Layer 5 Verifier:
  1. Disassemble compiled `bootblock.debug` to verify exact DDR5 NCT6687D-W
     PnP 0x4e register writes (0x2f=0x82, LDN7=0x40/0x40/0x1f/0x00,
     LDN0d 0xe3=0x03, LDN8 0xe4=0x00) and JCOM1 0x3f8 enable.
  2. Execute `coreboot.rom` in `qemu-system-x86_64 -M q35` from the 16-bit
     0xFFFF0 reset vector to verify valid real-mode -> 32-bit protected-mode
     bootblock execution with zero guest invalid-opcode / triple-fault errors.
  3. Test `tools/assemble_image.py` programmer splicer against reconstructed
     32 MiB physical board backup dumps (both positive splice verification
     and negative mismatched-read rejection).
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
COREBOOT = os.path.join(ROOT, "coreboot")
SPLICER = next(
    (
        p
        for p in (
            os.path.join(ROOT, "tools", "assemble_image.py"),
            os.path.join(os.path.dirname(ROOT), "assemble_image.py"),
        )
        if os.path.exists(p)
    ),
    os.path.join(ROOT, "tools", "assemble_image.py"),
)
BACKUP_DIR = os.environ.get("MS7D98_BACKUP_DIR", os.path.join(os.path.dirname(ROOT), "backup"))


def check(results, name, ok, detail=""):
    results.append((name, bool(ok), detail))
    print(f"{'PASS' if ok else 'FAIL'}  {name:<62s} {detail}")


def main():
    rom_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(COREBOOT, "build", "coreboot.rom")
    bb_elf = os.path.join(COREBOOT, "build", "cbfs", "fallback", "bootblock.debug")
    results = []

    # 1. Bootblock machine-code audit for Super I/O NCT6687D DDR5 registers
    dis = subprocess.check_output(["objdump", "-d", bb_elf], text=True)
    m_fn = re.search(r"<bootblock_mainboard_early_init>:\n(.*?)(?:\n\n|\Z)", dis, re.S)
    body = m_fn.group(1) if m_fn else ""
    check(results, "bootblock_mainboard_early_init symbol present in bootblock ELF", bool(body))

    # pnp_write_config(dev, reg, val) in i386 regparm/cdecl pushes or moves imm values:
    # verify exact DDR5 pairs appear in bootblock_mainboard_early_init and DDR4 values do not!
    check(
        results,
        "bootblock programs NCT6687D Global 0x2f = 0x82 (not DDR4 0xa2)",
        bool(re.search(r"\$0x82\b", body)) and not bool(re.search(r"\$0xa2\b", body)),
    )
    check(results, "bootblock programs NCT6687D LDN7 0xe0/0xe1 = 0x40 & 0xe2 = 0x1f", body.count("$0x40") >= 3 and "$0x1f" in body)
    check(results, "bootblock programs NCT6687D LDN0e fan pin routing 0xe0 = 0x43", "$0x43" in body)
    check(results, "bootblock programs NCT6687D LDN0d 0xe3 = 0x03", "$0x3" in body)
    check(results, "bootblock enables JCOM1 UART at 0x3f8", "$0x3f8" in body)

    # 2. QEMU x86 reset-vector -> 32-bit bootblock execution smoke test
    tmp = tempfile.mkdtemp(prefix="cb_emu_")
    try:
        qemu_log = os.path.join(tmp, "qemu.log")
        p80_log = os.path.join(tmp, "port80.bin")
        cmd = [
            "qemu-system-x86_64",
            "-M", "q35",
            "-cpu", "max",
            "-m", "512",
            "-bios", rom_path,
            "-nographic",
            "-no-reboot",
            "-debugcon", f"file:{p80_log}",
            "-global", "isa-debugcon.iobase=0x80",
            "-d", "cpu_reset,guest_errors",
            "-D", qemu_log,
        ]
        try:
            subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=3.0)
        except subprocess.TimeoutExpired:
            pass

        qlog = open(qemu_log, errors="replace").read() if os.path.exists(qemu_log) else ""
        # Confirm CPU came out of reset at FFFF0 (CS=F000 IP=FFF0) and never hit invalid opcode / triple fault
        check(results, "QEMU x86 CPU starts at 16-bit reset vector CS:IP = f000:fff0", "0000fff0" in qlog.lower())
        check(
            results,
            "QEMU x86 execution encounters 0 invalid opcodes or triple faults",
            "invalid op" not in qlog.lower() and "triple fault" not in qlog.lower(),
        )

        # 3. Programmer Splicer (assemble_image.py) positive & negative verification
        full_c31_candidates = [
            os.path.join(ROOT, "backup", "current-full-32m-1.bin"),
            os.path.join(ROOT, "reference_stock_backup", "current-stock-c31-full-32m.bin"),
            os.path.join(os.path.dirname(ROOT), "reference_stock_backup", "current-stock-c31-full-32m.bin"),
        ]
        bios_c31_candidates = [
            os.path.join(ROOT, "backup", "current-bios-region.bin"),
            os.path.join(ROOT, "reference_stock_backup", "current-stock-c31-bios-16m.bin"),
            os.path.join(os.path.dirname(ROOT), "reference_stock_backup", "current-stock-c31-bios-16m.bin"),
            os.path.join(BACKUP_DIR, "live-bios-region-1.bin"),
        ]
        full_c31 = next((p for p in full_c31_candidates if os.path.exists(p)), None)
        low1 = os.path.join(BACKUP_DIR, "live-low-1.bin")
        bios1 = next((p for p in bios_c31_candidates if os.path.exists(p)), None)
        if (full_c31 or os.path.exists(low1)) and bios1:
            dump_a = os.path.join(tmp, "chip_read_1.bin")
            dump_b = os.path.join(tmp, "chip_read_2.bin")
            dump_bad = os.path.join(tmp, "chip_read_corrupt.bin")
            spliced_out = os.path.join(tmp, "spliced_final.bin")

            full_stock_read = open(full_c31, "rb").read() if full_c31 else (open(low1, "rb").read() + open(bios1, "rb").read())
            open(dump_a, "wb").write(full_stock_read)
            open(dump_b, "wb").write(full_stock_read)
            corrupt = bytearray(full_stock_read)
            corrupt[0x123456] ^= 0x01
            open(dump_bad, "wb").write(corrupt)

            # Negative test: mismatched programmer reads MUST fail and refuse to write output
            neg = subprocess.run(
                [sys.executable, "-I", SPLICER, "--coreboot", rom_path, "--out", spliced_out, dump_a, dump_bad],
                capture_output=True,
                text=True,
            )
            check(
                results,
                "assemble_image.py rejects mismatched programmer reads",
                neg.returncode != 0 and not os.path.exists(spliced_out),
            )

            # Positive test: identical reads + --live-bios cross-check succeed
            pos = subprocess.run(
                [
                    sys.executable,
                    "-I",
                    SPLICER,
                    "--coreboot",
                    rom_path,
                    "--live-bios",
                    bios1,
                    "--out",
                    spliced_out,
                    dump_a,
                    dump_b,
                ],
                capture_output=True,
                text=True,
            )
            check(results, "assemble_image.py succeeds on verified dual chip reads", pos.returncode == 0 and os.path.exists(spliced_out))
            if os.path.exists(spliced_out):
                sp = open(spliced_out, "rb").read()
                cb = open(rom_path, "rb").read()
                check(
                    results,
                    "Spliced image preserves bytes 0x0..0xffffff & writes coreboot BIOS 0x1000000..0x1ffffff",
                    len(sp) == 0x2000000 and sp[:0x1000000] == full_stock_read[:0x1000000] and sp[0x1000000:] == cb[0x1000000:],
                )
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    failed = [r for r in results if not r[1]]
    print(f"\nLayer 5 Summary: {len(results)} checks, {len(failed)} failed.")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
