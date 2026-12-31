#!/usr/bin/env python3
"""Assemble a safe external-programmer image by splicing ONLY the BIOS region
(0x1000000-0x1ffffff) of coreboot.rom onto verified full-chip reads of the
board's physical W25Q256JWFQ (1.8V, 32 MiB) SPI flash.

Usage:
  python3 -I tools/assemble_image.py \
          --coreboot release/coreboot-ms7d98-pro-b760-vc-wifi-ddr5.rom \
          --out final-to-flash.bin dump1.bin dump2.bin [--live-bios live-bios-region-1.bin]

Refuses to produce output unless every safety check passes.
"""
import argparse
import hashlib
import struct

SIZE = 0x2000000
BIOS_START, BIOS_END = 0x1000000, 0x2000000


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def regions(d: bytes) -> dict[int, tuple[int, int]]:
    """Parse the Intel flash descriptor region table -> {index: (base, limit)}."""
    if struct.unpack_from("<I", d, 0x10)[0] != 0x0FF0A55A:
        raise SystemExit("FAIL: no Intel flash descriptor signature at 0x10")
    flmap0 = struct.unpack_from("<I", d, 0x14)[0]
    frba = ((flmap0 >> 16) & 0xFF) << 4
    out = {}
    for i in range(16):
        v = struct.unpack_from("<I", d, frba + 4 * i)[0]
        base = (v & 0x7FFF) << 12
        limit = ((v >> 16) & 0x7FFF) << 12 | 0xFFF
        if limit > base and v != 0xFFFFFFFF:
            out[i] = (base, limit)
    return out


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("dumps", nargs="+", help="full-chip reads from the 1.8V programmer (at least 2)")
    ap.add_argument("--coreboot", required=True, help="32 MiB built coreboot ROM")
    ap.add_argument("--out", required=True, help="output 32 MiB spliced ROM")
    ap.add_argument("--live-bios", help="BIOS region previously read through Linux, for cross-check")
    a = ap.parse_args()

    if len(a.dumps) < 2:
        raise SystemExit("FAIL: give at least two independent reads of the chip")
    ds = [open(p, "rb").read() for p in a.dumps]
    for p, d in zip(a.dumps, ds):
        print(f"{p}: {len(d)} bytes sha256 {sha(d)}")
        if len(d) != SIZE:
            raise SystemExit(f"FAIL: {p} is not exactly 32 MiB")
    if any(d != ds[0] for d in ds[1:]):
        bad = [
            i
            for i in range(0, SIZE, 0x10000)
            if any(d[i : i + 0x10000] != ds[0][i : i + 0x10000] for d in ds[1:])
        ]
        raise SystemExit(
            f"FAIL: the reads differ (first differing 64K block at {bad[0]:#x}, {len(bad)} blocks). "
            "Fix the wiring/contact and read again. Nothing was written."
        )
    dump = ds[0]
    print("OK: all reads identical")
    if dump.count(b"\xff") == SIZE or dump.count(b"\x00") == SIZE:
        raise SystemExit("FAIL: dump is blank (all 0xFF or all 0x00): the chip was not read")

    reg = regions(dump)
    print("descriptor regions:", {k: (hex(b), hex(l)) for k, (b, l) in reg.items()})
    if reg.get(1) != (BIOS_START, BIOS_END - 1):
        raise SystemExit(f"FAIL: BIOS region in the dump is {reg.get(1)}, expected 0x1000000-0x1ffffff")
    if reg.get(0) != (0, 0xFFF) or 2 not in reg:
        raise SystemExit("FAIL: descriptor/ME regions not as expected")
    me_b, me_l = reg[2]
    if b"$FPT" not in dump[me_b : me_l + 1]:
        raise SystemExit("FAIL: no ME partition table ($FPT) in the ME region of the dump")
    if b"$MSESGN$E7D98IMS." not in dump[BIOS_START:BIOS_END]:
        raise SystemExit(
            "FAIL: vendor BIOS marker (E7D98IMS) not found in the dump BIOS region; "
            "is this really the stock firmware of this board?"
        )
    print("OK: descriptor, ME region and vendor BIOS marker present")

    if a.live_bios:
        live = open(a.live_bios, "rb").read()
        nd = sum(
            1
            for i in range(0, len(live), 4096)
            if live[i : i + 4096] != dump[BIOS_START + i : BIOS_START + i + 4096]
        )
        code_same = (
            live[0x90000:0x7C0000] == dump[BIOS_START + 0x90000 : BIOS_START + 0x7C0000]
            and live[0x7E0000:] == dump[BIOS_START + 0x7E0000 :]
        )
        print(
            f"cross-check with Linux-read BIOS region: {nd} differing 4K blocks; code volumes identical: {code_same}"
        )
        if not code_same:
            raise SystemExit("FAIL: firmware code volumes differ between the programmer dump and the Linux read")

    cb = open(a.coreboot, "rb").read()
    if len(cb) != SIZE:
        raise SystemExit("FAIL: coreboot.rom is not 32 MiB")
    cbreg = regions(cb)
    if cbreg.get(1) != (BIOS_START, BIOS_END - 1):
        raise SystemExit("FAIL: coreboot.rom BIOS region does not match")
    cb_bios = cb[BIOS_START:BIOS_END]
    if b"__FMAP__" not in cb_bios or b"LARCHIVE" not in cb_bios:
        raise SystemExit("FAIL: coreboot BIOS region has no FMAP/CBFS")
    if cb_bios[-16:-13] in (b"\xff\xff\xff", b"\x00\x00\x00"):
        raise SystemExit("FAIL: no reset vector code at the top of the coreboot image")

    final = dump[:BIOS_START] + cb_bios
    assert len(final) == SIZE
    assert final[:BIOS_START] == dump[:BIOS_START], "outside-BIOS bytes changed"
    assert final[BIOS_START:] == cb_bios
    with open(a.out, "wb") as f:
        f.write(final)
    print(f"OK: bytes 0x0-0xffffff identical to your dump (sha256 {sha(dump[:BIOS_START])})")
    print(f"OK: bytes 0x1000000-0x1ffffff = coreboot BIOS region (sha256 {sha(cb_bios)})")
    print(f"WROTE {a.out}: sha256 {sha(final)}")
    print(f"ROLLBACK image = {a.dumps[0]}: sha256 {sha(dump)}")


if __name__ == "__main__":
    main()
