#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Zero-dependency extractor for official MSI 7D98vC7.zip / E7D98IMS.C70.

Extracts and SHA-256-verifies all 6 vendor binary blobs needed to build a full
32 MiB coreboot + EDK2 image for MSI PRO B760-VC WIFI HS BULK (MS-7D98 v2.0, DDR5):
  1. blobs/descriptor.bin          (4 KiB Intel Flash Descriptor)
  2. blobs/descriptor_unlocked.bin (4 KiB IFD with FLMSTR read/write unlocked)
  3. blobs/me.bin                  (Intel CSME 16.1.30.2361 region)
  4. blobs/hsphy_gen5.bin          (PCIe Gen5 HSPHY firmware for FMAP HSPHY_FW)
  5. blobs/vbt.bin & data.vbt      (Intel Video BIOS Table)
  6. blobs/RtkUndiDxe.efi          (Realtek RTL8125 X64 UEFI UNDI driver for PXE/HTTP Boot)
"""
import argparse
import hashlib
import lzma
import os
import shutil
import struct
import sys
import zipfile

EXPECTED_C70_SHA256 = "042a7292b1c156faffca1cde7bc1a4e6937578f76d092adb3a8f4e5c5aecdae9"

EXPECTED_BLOBS = {
    "descriptor.bin": "7f8d93184bc40941b3df29f646de4785d06b9232dea3170fbeb02da7313355b8",
    "descriptor_unlocked.bin": "8470a63a6bf725a22c2c0de6d1c3c0e78cd811cba75debdcf19d07d59480e38d",
    "me.bin": "04bd5535fb24f5081065035014e9426b56a1fb01b63f8f4c94d9081c9038f56d",
    "hsphy_gen5.bin": "3c55d8e12c753dca7231afb8227f873f216b575c3554c27fec0ad63a8de2f86f",
    "vbt.bin": "2d552ebc3ab60e54f65ca03b5fb0ff0d994d5edb18a498eeefafcc6ec09d8595",
    "RtkUndiDxe.efi": "cc35f5b76233e8c3219cd8bf9370cc0cdbb4d18576fd93e116d1544978702bc3",
}

LZMA_SECTION_GUID = bytes.fromhex("98584eee143959429d6edc7bd79403cf")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def load_c70_image(path: str) -> bytes:
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path, "r") as zf:
            for member in zf.namelist():
                if member.upper().endswith(".C70"):
                    return zf.read(member)
        raise RuntimeError(f"No *.C70 image found inside zip archive: {path}")
    with open(path, "rb") as f:
        return f.read()


def iter_lzma_volumes(c70: bytes):
    pos = 0x1000000
    while True:
        idx = c70.find(LZMA_SECTION_GUID, pos)
        if idx == -1:
            break
        pos = idx + 4
        for hdr_len in (24, 28):
            start = idx - 4 + hdr_len
            if start < 0x1000000 or start + 13 >= len(c70) or c70[start] != 0x5D:
                continue
            uncomp = struct.unpack_from("<Q", c70, start + 5)[0]
            if not (1024 <= uncomp <= 32 * 1024 * 1024):
                continue
            try:
                yield lzma.LZMADecompressor(lzma.FORMAT_ALONE).decompress(
                    c70[start : start + 0xC00000], max_length=uncomp
                )
            except Exception:
                continue


def extract_all(input_path: str, blobs_dir: str, mainboard_dir: str) -> None:
    c70 = load_c70_image(input_path)
    if len(c70) != 0x2000000:
        raise RuntimeError(f"Expected 33,554,432-byte (32 MiB) E7D98IMS.C70, got {len(c70)} bytes")

    c70_sha = sha256_bytes(c70)
    if c70_sha != EXPECTED_C70_SHA256:
        raise RuntimeError(
            f"E7D98IMS.C70 SHA-256 mismatch:\n  expected: {EXPECTED_C70_SHA256}\n  got:      {c70_sha}"
        )
    print(f"[OK] Verified E7D98IMS.C70 (32 MiB, SHA-256: {c70_sha})")

    extracted = {}
    extracted["descriptor.bin"] = c70[0x0000:0x1000]

    desc_unlocked = bytearray(extracted["descriptor.bin"])
    desc_unlocked[0x80:0x8C] = b"\xff" * 12
    desc_unlocked[0x90:0x94] = b"\xff" * 4
    extracted["descriptor_unlocked.bin"] = bytes(desc_unlocked)

    extracted["me.bin"] = c70[0x1000:0x3D9000]
    extracted["hsphy_gen5.bin"] = c70[0x18D680 : 0x18D680 + 27004]

    for dec in iter_lzma_volumes(c70):
        if "vbt.bin" not in extracted:
            vpos = 0
            while True:
                idx = dec.find(b"$VBT ", vpos)
                if idx == -1:
                    break
                vpos = idx + 5
                if idx + 8665 <= len(dec):
                    cand = dec[idx : idx + 8665]
                    if sha256_bytes(cand) == EXPECTED_BLOBS["vbt.bin"]:
                        extracted["vbt.bin"] = cand
                        break
        if "RtkUndiDxe.efi" not in extracted:
            mpos = 0
            while True:
                mz = dec.find(b"MZ", mpos)
                if mz == -1:
                    break
                mpos = mz + 2
                if mz + 166352 <= len(dec):
                    cand = dec[mz : mz + 166352]
                    if sha256_bytes(cand) == EXPECTED_BLOBS["RtkUndiDxe.efi"]:
                        extracted["RtkUndiDxe.efi"] = cand
                        break
        if "vbt.bin" in extracted and "RtkUndiDxe.efi" in extracted:
            break

    os.makedirs(blobs_dir, exist_ok=True)
    for name, exp_sha in EXPECTED_BLOBS.items():
        if name not in extracted:
            raise RuntimeError(f"Failed to locate {name} inside E7D98IMS.C70")
        got_sha = sha256_bytes(extracted[name])
        if got_sha != exp_sha:
            raise RuntimeError(f"{name} SHA-256 mismatch: expected {exp_sha}, got {got_sha}")
        out_p = os.path.join(blobs_dir, name)
        with open(out_p, "wb") as f:
            f.write(extracted[name])
        print(f"[OK] Extracted {out_p} ({len(extracted[name])} bytes, SHA-256: {got_sha})")

    if os.path.isdir(mainboard_dir):
        vbt_dst = os.path.join(mainboard_dir, "data.vbt")
        shutil.copyfile(os.path.join(blobs_dir, "vbt.bin"), vbt_dst)
        print(f"[OK] Installed {vbt_dst}")


def main() -> int:
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser(description="Extract verified MS-7D98 DDR5 blobs from official MSI 7D98vC7.zip / E7D98IMS.C70")
    ap.add_argument("c70", help="Path to official MSI 7D98vC7.zip or E7D98IMS.C70")
    ap.add_argument("--blobs-dir", default=os.path.join(root, "blobs"), help="Output blobs/ directory")
    ap.add_argument(
        "--mainboard-dir",
        default=os.path.join(root, "src", "mainboard", "msi", "ms7d98"),
        help="Mainboard directory to receive data.vbt",
    )
    args = ap.parse_args()
    extract_all(args.c70, args.blobs_dir, args.mainboard_dir)
    return 0


if __name__ == "__main__":
    sys.exit(main())
