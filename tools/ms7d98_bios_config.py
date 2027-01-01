#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""
Live Linux Coreboot + EDK2 SMMSTORE BIOS Option Reader & Updater for MSI MS-7D98.

Safely inspects or updates coreboot CFR options (gEficorebootNvDataGuid) directly
inside the 512 KiB SMMSTORE SPI flash region (0x01020000..0x0109ffff) in-place on
their existing 4 KiB flash sector — keeping EDK2 VariableSmm's SMRAM
NonVolatileLastVariableOffset 100% synchronized while Linux is running.

Examples:
  sudo python3 tools/ms7d98_bios_config.py list
  sudo python3 tools/ms7d98_bios_config.py get peg_gen5
  sudo python3 tools/ms7d98_bios_config.py set peg_gen5 1   # Enable PCIe 5.0 x16 (32 GT/s) w/ auto Gen4 fallback
  sudo python3 tools/ms7d98_bios_config.py set peg_gen5 0   # Lock PCI_E1 to PCIe 4.0 x16 (16 GT/s)
"""

from __future__ import annotations

import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROM_SIZE = 0x02000000
SMMSTORE_OFFSET = 0x01020000
SMMSTORE_SIZE = 0x00080000
SECTOR_SIZE = 0x1000

CFR_GUID = bytes.fromhex("1d4caece5b338546a4a0fc4a94eea085")
AUTH_VARSTORE_GUID = bytes.fromhex("782cf3aa7b949a43a1802e144ec37792")
VAR_ADDED = 0x3F


def find_flashrom() -> tuple[str, dict[str, str]]:
    here = Path(__file__).resolve().parent
    candidates = [
        here / "bin/flashrom",
        here / "linux_offline_tools/bin/flashrom",
        here.parent / "linux_offline_tools/bin/flashrom",
    ]
    found = shutil.which("flashrom")
    if found:
        candidates.append(Path(found))

    for cand in candidates:
        if cand.is_file() and os.access(cand, os.X_OK):
            env = os.environ.copy()
            lib_dir = cand.parent.parent / "lib"
            if lib_dir.is_dir():
                env["LD_LIBRARY_PATH"] = f"{lib_dir}:{env.get('LD_LIBRARY_PATH', '')}"
            return str(cand), env

    raise RuntimeError("flashrom binary not found. Install flashrom or place linux_offline_tools/bin/flashrom alongside this script.")


def read_flash_range(flashrom: str, env: dict[str, str], start: int, end: int) -> bytes:
    with tempfile.TemporaryDirectory(prefix="ms7d98_cfr_") as tmp:
        layout_path = Path(tmp) / "region.layout"
        img_path = Path(tmp) / "read.rom"
        layout_path.write_text(f"{start:08x}:{end:08x} target\n", encoding="ascii")
        cmd = [flashrom, "-p", "internal", "-l", str(layout_path), "-i", "target", "-r", str(img_path)]
        res = subprocess.run(cmd, env=env, capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(f"flashrom read failed:\n{res.stdout}\n{res.stderr}")
        raw = img_path.read_bytes()
        if len(raw) != ROM_SIZE:
            raise RuntimeError(f"Unexpected flashrom image size: {len(raw)}")
        return raw[start : end + 1]


def write_flash_sector(flashrom: str, env: dict[str, str], sector_addr: int, sector_bytes: bytes) -> None:
    if len(sector_bytes) != SECTOR_SIZE or (sector_addr & (SECTOR_SIZE - 1)) != 0:
        raise ValueError("Invalid 4 KiB sector alignment or size")
    if not (SMMSTORE_OFFSET <= sector_addr < SMMSTORE_OFFSET + SMMSTORE_SIZE):
        raise ValueError("Refusing to write outside SMMSTORE region")

    with tempfile.TemporaryDirectory(prefix="ms7d98_cfr_w_") as tmp:
        layout_path = Path(tmp) / "sector.layout"
        img_path = Path(tmp) / "write.rom"
        end_addr = sector_addr + SECTOR_SIZE - 1
        layout_path.write_text(f"{sector_addr:08x}:{end_addr:08x} target\n", encoding="ascii")

        full = bytearray(b"\xff" * ROM_SIZE)
        full[sector_addr : sector_addr + SECTOR_SIZE] = sector_bytes
        img_path.write_bytes(full)

        cmd = [
            flashrom,
            "-p",
            "internal",
            "-l",
            str(layout_path),
            "-i",
            "target",
            "--noverify-all",
            "-w",
            str(img_path),
        ]
        res = subprocess.run(cmd, env=env, capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(f"flashrom write failed:\n{res.stdout}\n{res.stderr}")


def parse_cfr_variables(smm: bytes) -> dict[str, dict[str, int | bytes]]:
    if len(smm) != SMMSTORE_SIZE:
        raise ValueError(f"Expected {SMMSTORE_SIZE}-byte SMMSTORE, got {len(smm)}")

    fv_len, sig, _attr, hdr_len = struct.unpack_from("<QI4sH", smm, 32)
    if fv_len != SMMSTORE_SIZE or sig != 0x4856465F:  # '_FVH'
        raise RuntimeError(f"Invalid SMMSTORE EFI_FIRMWARE_VOLUME_HEADER (len=0x{fv_len:x}, sig=0x{sig:x})")

    vs_guid = smm[hdr_len : hdr_len + 16]
    vs_size, vs_fmt, vs_state = struct.unpack_from("<IBB", smm, hdr_len + 16)
    if vs_guid != AUTH_VARSTORE_GUID or vs_fmt != 0x5A or vs_state != 0xFE:
        raise RuntimeError("Unexpected EFI VARIABLE_STORE_HEADER format/GUID")

    pos = hdr_len + 28
    limit = hdr_len + vs_size
    active: dict[str, dict[str, int | bytes]] = {}

    while pos + 60 <= limit:
        start_id, state, _rsv, attr = struct.unpack_from("<HBBI", smm, pos)
        if start_id == 0xFFFF:
            if not all(b == 0xFF for b in smm[pos:limit]):
                raise RuntimeError(f"Non-0xFF byte found after variable store end (+0x{pos:x})")
            break
        if start_id != 0x55AA:
            raise RuntimeError(f"Corrupt variable StartId 0x{start_id:04x} at +0x{pos:x}")

        _pub_idx, name_sz, data_sz = struct.unpack_from("<III", smm, pos + 32)
        guid = smm[pos + 44 : pos + 60]
        name_off = pos + 60
        data_off = name_off + name_sz
        if data_off + data_sz > limit or name_sz < 4 or (name_sz % 2) != 0:
            raise RuntimeError(f"Out-of-bounds variable record at +0x{pos:x}")

        if guid == CFR_GUID and state == VAR_ADDED:
            name = smm[name_off : name_off + name_sz - 2].decode("utf-16le")
            raw_data = smm[data_off : data_off + data_sz]
            active[name] = {
                "hdr_off": pos,
                "data_off": data_off,
                "data_sz": data_sz,
                "attr": attr,
                "raw": raw_data,
            }

        pos += (60 + name_sz + data_sz + 3) & ~3

    return active


def decode_val(raw: bytes) -> str:
    if len(raw) == 1:
        return f"{raw[0]} (0x{raw[0]:02x})"
    if len(raw) == 2:
        v = struct.unpack("<H", raw)[0]
        return f"{v} (0x{v:04x})"
    if len(raw) == 4:
        v = struct.unpack("<I", raw)[0]
        return f"{v} (0x{v:08x})"
    if len(raw) == 8:
        v = struct.unpack("<Q", raw)[0]
        return f"{v} (0x{v:016x})"
    return raw.hex()


def read_peg_cmos_state() -> list[int] | None:
    try:
        with open("/dev/port", "r+b", buffering=0) as f:
            vals = []
            for reg in range(0xFC, 0x100):
                f.seek(0x72)
                f.write(bytes([reg & 0x7F]))
                f.seek(0x73)
                vals.append(f.read(1)[0])
            return vals
    except OSError:
        return None


def reset_peg_cmos_fallback() -> None:
    # Clean peg_state: magic=0xc5, flags=0x00, fails/resets=0x00, checksum=0xf6
    clean = [0xC5, 0x00, 0x00, 0xF6]
    with open("/dev/port", "r+b", buffering=0) as f:
        for idx, reg in enumerate(range(0xFC, 0x100)):
            f.seek(0x72)
            f.write(bytes([reg & 0x7F]))
            f.seek(0x73)
            f.write(bytes([clean[idx]]))


def main() -> int:
    if os.geteuid() != 0:
        print("ERROR: Please run with sudo.", file=sys.stderr)
        return 1

    ap = argparse.ArgumentParser(description="MS-7D98 Live Linux Coreboot BIOS Option Tool")
    ap.add_argument(
        "--backup-dir",
        default=str(Path(__file__).resolve().parent.parent / "backups/smmstore"),
        help="Directory to store pre-change 512 KiB SMMSTORE backups",
    )
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("list", help="List all active coreboot BIOS Setup (CFR) options in SMMSTORE")

    p_get = sub.add_parser("get", help="Read one BIOS Setup option from SMMSTORE")
    p_get.add_argument("name", help="CFR option name (e.g. peg_gen5)")

    p_set = sub.add_parser("set", help="Update an integer BIOS Setup option in SMMSTORE")
    p_set.add_argument("name", help="CFR option name (e.g. peg_gen5)")
    p_set.add_argument("value", type=lambda s: int(s, 0), help="Integer value (e.g. 1 or 0)")

    args = ap.parse_args()
    flashrom, env = find_flashrom()
    smm = read_flash_range(flashrom, env, SMMSTORE_OFFSET, SMMSTORE_OFFSET + SMMSTORE_SIZE - 1)
    active = parse_cfr_variables(smm)

    if args.cmd == "list":
        for name in sorted(active):
            info = active[name]
            print(f"{name:32s} = {decode_val(info['raw'])}")  # type: ignore[arg-type]
        return 0

    if args.cmd == "get":
        if args.name not in active:
            print(f"ERROR: Option '{args.name}' not found in SMMSTORE.", file=sys.stderr)
            return 1
        info = active[args.name]
        print(f"{args.name} = {decode_val(info['raw'])}")  # type: ignore[arg-type]
        if args.name == "peg_gen5":
            cmos = read_peg_cmos_state()
            if cmos is not None:
                flags = cmos[1]
                fb = "FALLBACK_ACTIVE" if (flags & 0x02) else "READY (no fallback latched)"
                print(f"CMOS peg_state (0xFC..0xFF): {[hex(x) for x in cmos]} -> {fb}")
        return 0

    if args.cmd == "set":
        if args.name not in active:
            print(f"ERROR: Option '{args.name}' not found in SMMSTORE.", file=sys.stderr)
            return 1
        info = active[args.name]
        data_off = int(info["data_off"])
        data_sz = int(info["data_sz"])
        attr = int(info["attr"])
        old_raw = bytes(info["raw"])  # type: ignore[arg-type]

        if (attr & 0x04) != 0:
            print(
                f"ERROR: '{args.name}' has EFI_VARIABLE_RUNTIME_ACCESS; update via /sys/firmware/efi/efivars instead.",
                file=sys.stderr,
            )
            return 1

        if data_sz not in (1, 2, 4, 8):
            print(f"ERROR: '{args.name}' has non-integer size ({data_sz} bytes).", file=sys.stderr)
            return 1

        fmt = {1: "<B", 2: "<H", 4: "<I", 8: "<Q"}[data_sz]
        new_raw = struct.pack(fmt, args.value)

        sec_start = (data_off // SECTOR_SIZE) * SECTOR_SIZE
        sec_end = ((data_off + data_sz - 1) // SECTOR_SIZE) * SECTOR_SIZE

        if old_raw == new_raw and args.name != "peg_gen5":
            print(f"{args.name} is already set to {decode_val(new_raw)} — no flash write needed.")
            return 0

        backup_dir = Path(args.backup_dir)
        backup_dir.mkdir(parents=True, exist_ok=True)
        ts = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
        backup_file = backup_dir / f"smmstore_before_{args.name}_{ts}.bin"
        backup_file.write_bytes(smm)

        new_smm = bytearray(smm)
        new_smm[data_off : data_off + data_sz] = new_raw

        recheck = parse_cfr_variables(bytes(new_smm))
        if bytes(recheck[args.name]["raw"]) != new_raw or len(recheck) != len(active):  # type: ignore[arg-type]
            raise RuntimeError("Internal validation of updated SMMSTORE buffer failed; aborting.")

        if old_raw != new_raw:
            for sec_off in range(sec_start, sec_end + 1, SECTOR_SIZE):
                phys_addr = SMMSTORE_OFFSET + sec_off
                write_flash_sector(flashrom, env, phys_addr, bytes(new_smm[sec_off : sec_off + SECTOR_SIZE]))

        if args.name == "peg_gen5" and args.value == 1:
            reset_peg_cmos_fallback()

        verify_smm = read_flash_range(flashrom, env, SMMSTORE_OFFSET, SMMSTORE_OFFSET + SMMSTORE_SIZE - 1)
        if verify_smm != bytes(new_smm):
            raise RuntimeError("Post-write SMMSTORE readback differed from expected image!")
        verify_vars = parse_cfr_variables(verify_smm)
        print(f"[OK] Backup saved : {backup_file}")
        print(f"[OK] Previous     : {args.name} = {decode_val(old_raw)}")
        print(f"[OK] Verified SPI : {args.name} = {decode_val(bytes(verify_vars[args.name]['raw']))}")  # type: ignore[arg-type]
        if args.name == "peg_gen5" and args.value == 1:
            print("[OK] CMOS 0xFC..0xFF peg_state armed clean for PCIe 5.0 (32 GT/s) trial on next reboot.")
        print("Reboot (`sudo reboot`) whenever you are ready for the change to take effect.")
        return 0

    return 1


if __name__ == "__main__":
    sys.exit(main())
