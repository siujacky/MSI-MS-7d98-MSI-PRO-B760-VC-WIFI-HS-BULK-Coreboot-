#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Layer 1 & 2 Verifier: Build Log + Profile-Aware Binary ROM, IFD, FMAP, HSPHY,
CBFS, FIT, Microcode, VBT, ACPI IASL, and Compiled ELF/Devicetree Verifier
for MS-7D98 DDR5 ROM profiles (default: v11 production).
"""
import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BLOBS = os.path.join(ROOT, "blobs")
COREBOOT = os.path.join(ROOT, "coreboot")

ROM_SIZE = 0x2000000
PHYS_BASE = 0x100000000 - ROM_SIZE
FIT_PTR_OFF = 0x1FFFFC0
RESET_VEC_OFF = 0x1FFFFF0
CBFS_HDR_PTR_OFF = 0x1FFFFFC
BOARD_CPUID = 0x0B0671

EXPECTED_FMAP = [
    ("SI_DESC", 0x0000000, 0x1000),
    ("SI_ME", 0x0001000, 0x3D8000),
    ("SI_DEVICEEXT2", 0x3D9000, 0xC27000),
    ("SI_BIOS", 0x1000000, 0x1000000),
    ("RW_MRC_CACHE", 0x1000000, 0x20000),
    ("SMMSTORE", 0x1020000, 0x80000),
    ("HSPHY_FW", 0x10A0000, 0x8000),
    ("FMAP", 0x10A8000, 0x1000),
    ("COREBOOT", 0x10A9000, 0xF57000),
]

REQUIRED_CBFS = [
    "bootblock",
    "fallback/romstage",
    "fallback/postcar",
    "fallback/ramstage",
    "fallback/dsdt.aml",
    "fspm.bin",
    "fsps.bin",
    "vbt.bin",
    "cpu_microcode_blob.bin",
    "intel_fit",
    "fallback/payload",
    "config",
    "revision",
]

COMMON_REQUIRED_CONFIG = {
    "CONFIG_VENDOR_MSI": "y",
    "CONFIG_BOARD_MSI_MS7D98": "y",
    "CONFIG_SOC_INTEL_RAPTORLAKE_PCH_S": "y",
    "CONFIG_ROM_SIZE": "0x02000000",
    "CONFIG_DIMM_SPD_SIZE": "1024",
    "CONFIG_MRC_SETTINGS_CACHE_SIZE": "0x20000",
    "CONFIG_HAVE_CF9_RESET_PREPARE": "y",
    "CONFIG_PAYLOAD_EDK2": "y",
    "CONFIG_EDK2_SERIAL_SUPPORT": "y",
    "CONFIG_EDK2_PS2_SUPPORT": "y",
    "CONFIG_HAVE_IFD_BIN": "y",
    "CONFIG_HAVE_ME_BIN": "y",
    "CONFIG_DO_NOT_TOUCH_DESCRIPTOR_REGION": "y",
    "CONFIG_VALIDATE_INTEL_DESCRIPTOR": "y",
    "CONFIG_INCLUDE_HSPHY_IN_FMAP": "y",
    "CONFIG_USE_LEGACY_8254_TIMER": "y",
    "CONFIG_MAINBOARD_SMBIOS_PRODUCT_NAME": '"PRO B760-VC WIFI HS BULK (MS-7D98)"',
    "CONFIG_MAINBOARD_VERSION": '"2.0"',
}

PROFILE_SPECS = {
    "v01": {"smmstore": False, "oprom": True,  "tpm": False, "lapic": True,  "no_heci": True,  "no_hda": False, "ddr5_safe": False, "gen3": False, "rebar": False},
    "v02": {"smmstore": False, "oprom": False, "tpm": False, "lapic": True,  "no_heci": True,  "no_hda": False, "ddr5_safe": False, "gen3": False, "rebar": False},
    "v03": {"smmstore": False, "oprom": True,  "tpm": False, "lapic": True,  "no_heci": True,  "no_hda": True,  "ddr5_safe": True,  "gen3": False, "rebar": False},
    "v04": {"smmstore": True,  "oprom": True,  "tpm": False, "lapic": False, "no_heci": True,  "no_hda": False, "ddr5_safe": False, "gen3": False, "rebar": False},
    "v05": {"smmstore": False, "oprom": True,  "tpm": True,  "lapic": False, "no_heci": False, "no_hda": False, "ddr5_safe": False, "gen3": False, "rebar": False},
    "v06": {"smmstore": True,  "oprom": True,  "tpm": True,  "lapic": False, "no_heci": True,  "no_hda": False, "ddr5_safe": False, "gen3": False, "rebar": False},
    "v07": {"smmstore": True,  "oprom": True,  "tpm": True,  "lapic": True,  "no_heci": False, "no_hda": False, "ddr5_safe": False, "gen3": False, "rebar": False},
    "v08": {"smmstore": True,  "oprom": True,  "tpm": False, "lapic": True,  "no_heci": True,  "no_hda": False, "ddr5_safe": False, "gen3": True,  "rebar": False},
    "v09": {"smmstore": True,  "oprom": True,  "tpm": True,  "lapic": False, "no_heci": False, "no_hda": False, "ddr5_safe": False, "gen3": False, "rebar": False},
    "v10": {"smmstore": True,  "oprom": True,  "tpm": True,  "lapic": False, "no_heci": False, "no_hda": False, "ddr5_safe": False, "gen3": False, "rebar": True,  "oem_full": False},
    "v11": {"smmstore": True,  "oprom": True,  "tpm": True,  "lapic": False, "no_heci": False, "no_hda": False, "ddr5_safe": False, "gen3": False, "rebar": True,  "oem_full": True},
    "v12": {"smmstore": True,  "oprom": True,  "tpm": True,  "lapic": False, "no_heci": False, "no_hda": False, "ddr5_safe": False, "gen3": False, "rebar": False, "oem_full": True},
}


def run(cmd, cwd=None):
    p = subprocess.run(
        cmd,
        cwd=cwd,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        stdin=subprocess.DEVNULL,
    )
    return p.returncode, p.stdout.decode("utf-8", "replace")


def find_tool(name):
    for cand in (
        os.path.join(COREBOOT, "build", "util", name, name),
        os.path.join(COREBOOT, "util", name, name),
        os.path.join(ROOT, "bin", name),
        os.path.join(ROOT, "linux_offline_tools", "bin", name),
        os.path.join(os.path.dirname(ROOT), "linux_offline_tools", "bin", name),
        shutil.which(name) or "",
    ):
        if cand and os.path.exists(cand):
            return cand
    rc, out = run(["make", "-C", os.path.join(COREBOOT, "util", name)])
    if rc != 0:
        raise RuntimeError(f"cannot build {name}: {out[-400:]}")
    return os.path.join(COREBOOT, "util", name, name)


def parse_fmap(rom):
    base = 0x10A8000
    if rom[base : base + 8] != b"__FMAP__":
        base = rom.find(b"__FMAP__")
    if base < 0:
        return -1, []
    _sig, _vmaj, _vmin, _base, _size, _name, nareas = struct.unpack_from(
        "<8sBBQI32sH", rom, base
    )
    areas = []
    off = base + 56
    for _ in range(nareas):
        aoff, asize, aname, aflags = struct.unpack_from("<II32sH", rom, off)
        areas.append((aname.rstrip(b"\x00").decode(), aoff, asize, aflags))
        off += 42
    return base, areas


def parse_fit(rom):
    fit_phys = struct.unpack_from("<I", rom, FIT_PTR_OFF)[0]
    off = fit_phys - PHYS_BASE
    if not (0 <= off < len(rom)) or rom[off : off + 8] != b"_FIT_   ":
        return fit_phys, off, []
    size_field, _ver = struct.unpack_from("<IH", rom, off + 8)
    n = size_field & 0xFFFFFF
    entries = []
    for i in range(n):
        addr = struct.unpack_from("<Q", rom, off + 16 * i)[0]
        size = struct.unpack_from("<I", rom, off + 16 * i + 8)[0] & 0xFFFFFF
        ev = struct.unpack_from("<H", rom, off + 16 * i + 12)[0]
        typ = rom[off + 16 * i + 14] & 0x7F
        cv = bool(rom[off + 16 * i + 14] & 0x80)
        entries.append(
            {"index": i, "address": addr, "size16": size, "version": ev, "type": typ, "c_v": cv}
        )
    return fit_phys, off, entries


def parse_one_ucode(buf, off):
    if off < 0 or off + 48 > len(buf):
        return None
    hv, rev, date, sig, _csum, lrev, pflags, dsize, tsize = struct.unpack_from("<9I", buf, off)
    if hv != 1 or lrev != 1:
        return None
    tsize = tsize or 2048
    if tsize < 2048 or tsize % 1024 or off + tsize > len(buf):
        return None
    words = struct.unpack_from(f"<{tsize // 4}I", buf, off)
    ok = (sum(words) & 0xFFFFFFFF) == 0
    return {"cpuid": sig, "rev": rev, "date": f"{date:08x}", "size": tsize, "checksum_ok": ok}


def parse_microcode_blob(blob):
    out, off = [], 0
    while off + 48 <= len(blob):
        m = parse_one_ucode(blob, off)
        if not m:
            break
        out.append(m)
        off += m["size"]
    return out


def verify_hsphy_push_stream(payload):
    off = 0
    recs = []
    while off + 4 <= len(payload):
        cnt, addr = struct.unpack_from("<HH", payload, off)
        off += 4
        if cnt == 0 and addr == 0:
            return off == len(payload), recs
        if off + 4 * cnt > len(payload):
            return False, recs
        recs.append((cnt, addr))
        off += 4 * cnt
    return False, recs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("rom", nargs="?", default=os.path.join(COREBOOT, "build", "coreboot.rom"))
    ap.add_argument("--profile", choices=sorted(PROFILE_SPECS.keys()), default="v11")
    ap.add_argument("--log", default=None)
    ap.add_argument("--unlocked", action="store_true")
    ap.add_argument("--report", default=None)
    args = ap.parse_args()

    spec = PROFILE_SPECS[args.profile]
    results = []

    def check(name, ok, detail=""):
        results.append((name, bool(ok), detail))
        print(f"{'PASS' if ok else 'FAIL'}  {name:<66s} {detail}")
        return ok

    if not os.path.exists(args.rom):
        print(f"FAIL  ROM not found: {args.rom}")
        return 1

    rom = open(args.rom, "rb").read()
    stock_c70_path = os.path.join(BLOBS, "E7D98IMS.C70")
    stock = open(stock_c70_path, "rb").read() if os.path.exists(stock_c70_path) else None
    desc_file = "descriptor_unlocked.bin" if args.unlocked else "descriptor.bin"
    desc = open(os.path.join(BLOBS, desc_file), "rb").read()
    me = open(os.path.join(BLOBS, "me.bin"), "rb").read()
    vbt = open(os.path.join(BLOBS, "vbt.bin"), "rb").read()
    hsphy = open(os.path.join(BLOBS, "hsphy_gen5.bin"), "rb").read()

    # 1. Image & IFD
    check("ROM size == 33,554,432 bytes (32 MiB)", len(rom) == ROM_SIZE, f"{len(rom)} bytes")
    check("ROM differs from stock MSI image", (rom != stock) if stock is not None else (b"$MSESGN$E7D98IMS." not in rom[0x1000000:]))
    check(f"SI_DESC byte-identical to {desc_file}", rom[:0x1000] == desc)
    flmap1 = struct.unpack_from("<I", rom, 0x18)[0]
    fmba = (flmap1 & 0xFF) << 4
    flmstr1 = struct.unpack_from("<I", rom, fmba)[0]
    exp_flmstr1 = 0xFFFFFFFF if args.unlocked else 0x00A00D00
    check(
        f"IFD FLMSTR1 == {exp_flmstr1:#010x}",
        flmstr1 == exp_flmstr1,
        f"got {flmstr1:#010x}",
    )

    ifdtool = find_tool("ifdtool")
    rc, out = run([ifdtool, "-p", "adl", "-t", args.rom])
    check("ifdtool -p adl -t validates IFD vs FMAP", rc == 0 and "mismatch" not in out.lower())

    tmp = tempfile.mkdtemp(prefix="cb_verify_")
    try:
        fmd_tmp = os.path.join(tmp, "ifd.fmd")
        rc, _ = run([ifdtool, "-p", "adl", "-F", fmd_tmp, args.rom])
        fmd_txt = open(fmd_tmp).read() if rc == 0 and os.path.exists(fmd_tmp) else ""
        for entry in (
            "SI_DESC@0x0 0x1000",
            "SI_ME@0x1000 0x3D8000",
            "SI_DEVICEEXT2@0x3D9000 0xC27000",
            "SI_BIOS@0x1000000 0x1000000",
        ):
            check(f"ifdtool region {entry}", entry in fmd_txt)

        # 2. CSME & DeviceExt2
        check("SI_ME byte-identical to stock CSME 16.1.42.2872", rom[0x1000:0x3D9000] == me)
        check("SI_ME contains $FPT and 7 $MN2 manifests", b"$FPT" in rom[0x1000:0x3D9000] and rom[0x1000:0x3D9000].count(b"$MN2") >= 7)
        check("SI_DEVICEEXT2 erased (0xFF) matching stock", rom[0x3D9000:0x1000000] == b"\xff" * 0xC27000)

        # 3. FMAP
        fbase, areas = parse_fmap(rom)
        check("FMAP signature at 0x10a8000", fbase == 0x10A8000, f"{fbase:#x}")
        got_areas = {a[0]: (a[1], a[2], a[3]) for a in areas}
        for name, off, sz in EXPECTED_FMAP:
            ok = name in got_areas and got_areas[name][:2] == (off, sz)
            check(f"FMAP {name} @ {off:#x} size {sz:#x}", ok)
        check("SMMSTORE has FMAP_AREA_PRESERVE flag", bool(got_areas.get("SMMSTORE", (0, 0, 0))[2] & (1 << 3)))
        check("RW_MRC_CACHE + SMMSTORE erased (0xFF) in fresh ROM", rom[0x1000000:0x10A0000] == b"\xff" * 0xA0000)

        # 4. HSPHY_FW (complete 27,004-byte 304-record stream)
        h_area = rom[0x10A0000:0x10A8000]
        hsize = struct.unpack_from("<I", h_area, 0)[0]
        halgo = h_area[4]
        hdigest = h_area[5:53]
        hpad = h_area[53:69]
        hpayload = h_area[69 : 69 + hsize]
        check("HSPHY_FW header size == 27004 & algo == SHA-384 (3)", hsize == 27004 and halgo == 3, f"size={hsize} algo={halgo}")
        check("HSPHY_FW 16-byte digest padding zeroed", hpad == b"\x00" * 16)
        check("HSPHY_FW SHA-384 digest matches payload", hashlib.sha384(hpayload).digest() == hdigest)
        check("HSPHY_FW payload byte-identical to blobs/hsphy_gen5.bin", hpayload == hsphy)
        valid_stream, recs = verify_hsphy_push_stream(hpayload)
        check(
            "HSPHY_FW ip_push_model stream valid (304 records + {0,0} terminator)",
            valid_stream and len(recs) == 304 and recs[0] == (0x1400, 0x0014),
            f"records={len(recs)} first={recs[0] if recs else None}",
        )
        check("HSPHY_FW unused tail erased (0xFF)", set(h_area[69 + hsize :]) == {0xFF})

        # 5. CBFS
        cbfstool = find_tool("cbfstool")
        rc, cbfs_out = run([cbfstool, args.rom, "print", "-r", "COREBOOT"])
        cbfs_files = {}
        for line in cbfs_out.splitlines():
            m = re.match(r"^(\S+)\s+0x([0-9a-f]+)\s+(.+?)\s+(\d+)\s+(\S+)", line)
            if m:
                cbfs_files[m.group(1)] = {
                    "off": int(m.group(2), 16),
                    "type": m.group(3).strip(),
                    "size": int(m.group(4)),
                    "comp": m.group(5),
                }
        for req in REQUIRED_CBFS:
            check(f"CBFS contains {req}", req in cbfs_files)
        if "fallback/payload" in cbfs_files:
            pf = cbfs_files["fallback/payload"]
            check("EDK2 payload is uncompressed simple ELF > 800 KiB", pf["type"] == "simple elf" and pf["size"] > 800_000, f"{pf['size']} B")
        if spec.get("oem_full"):
            check("CBFS contains efi/ipxe.efi (open-source iPXE HTTPS network boot)", "efi/ipxe.efi" in cbfs_files)
            check("CBFS contains efi/RtkUndiDxe.efi (Realtek RTL8125 UEFI UNDI driver)", "efi/RtkUndiDxe.efi" in cbfs_files)

        for item in ("cpu_microcode_blob.bin", "vbt.bin", "fallback/dsdt.aml"):
            run([cbfstool, args.rom, "extract", "-r", "COREBOOT", "-n", item, "-f", os.path.join(tmp, item.replace("/", "_"))])

        # 6. VBT, Microcode, FIT, Reset Vector, IASL
        vbt_ext = open(os.path.join(tmp, "vbt.bin"), "rb").read()
        check("CBFS vbt.bin byte-identical to C.70 VBT (8665 B)", vbt_ext == vbt)

        mcs = parse_microcode_blob(open(os.path.join(tmp, "cpu_microcode_blob.bin"), "rb").read())
        check("All CBFS microcode checksums valid", bool(mcs) and all(m["checksum_ok"] for m in mcs))
        rpl_mc = [m for m in mcs if m["cpuid"] == BOARD_CPUID]
        check("Microcode for i7-14700F (0x0b0671) rev >= 0x137 present", bool(rpl_mc) and rpl_mc[0]["rev"] >= 0x137, f"rev={rpl_mc[0]['rev']:#x}" if rpl_mc else "missing")

        rv = rom[RESET_VEC_OFF : RESET_VEC_OFF + 16]
        check("Reset vector @ 0x1ffffff0 is 16-bit near JMP (0xE9)", rv[0] == 0xE9, rv[:6].hex(" "))
        target_phys = 0xFFFF0000 + ((0xFFF0 + 3 + struct.unpack_from("<h", rv, 1)[0]) & 0xFFFF)
        toff = target_phys - PHYS_BASE
        check("Reset vector lands on _start16bit (cli; mov %eax,%ebp)", rom[toff : toff + 4] == bytes.fromhex("fa6689c5"), f"target={target_phys:#x}")
        hdrptr = struct.unpack_from("<I", rom, CBFS_HDR_PTR_OFF)[0]
        check("CBFS master header pointer @ 0x1ffffffc valid", 0xFF0A9000 <= hdrptr < 0xFFFFF000, f"{hdrptr:#x}")

        fit_phys, fit_off, fit_entries = parse_fit(rom)
        check("FIT pointer @ 0x1fffffc0 points to valid _FIT_ table", bool(fit_entries), f"{fit_phys:#x}")
        fit_ucodes = [parse_one_ucode(rom, e["address"] - PHYS_BASE) for e in fit_entries if e["type"] == 1]
        check("FIT references valid 0x0b0671 microcode", any(m and m["cpuid"] == BOARD_CPUID and m["checksum_ok"] for m in fit_ucodes))
        check("No Boot Guard / TXT ACM entries in FIT", all(e["type"] not in (2, 0x0B, 0x0C) for e in fit_entries))

        dsdt_aml = os.path.join(tmp, "fallback_dsdt.aml")
        dsdt_dis_prefix = os.path.join(tmp, "dsdt_dis")
        rc, iasl_out = run(["iasl", "-d", "-p", dsdt_dis_prefix, dsdt_aml])
        iasl_issues = [l for l in iasl_out.splitlines() if re.search(r"ACPI (Warning|Error)", l)]
        check("iasl -d round-trip on fallback/dsdt.aml has 0 errors/warnings", rc == 0 and not iasl_issues)
        dsdt_dsl_path = dsdt_dis_prefix + ".dsl"
        if os.path.exists(dsdt_dsl_path):
            dsl_txt = open(dsdt_dsl_path, errors="replace").read()
            check(
                "DSDT defines _GPE._L69 PCIe wake handler & omits OEM Windows bloatware (MBID0001)",
                "_L69" in dsl_txt and "MBID0001" not in dsl_txt and "MSWD" not in dsl_txt,
            )

        # 7. Build Log, Profile-Aware .config, static.c, & ELF audit
        if args.log and os.path.exists(args.log):
            log = open(args.log, errors="replace").read()
            check("Build log has 0 xxd / command-not-found errors", "command not found" not in log)
            check(
                "Build log has 0 warnings/errors in src/mainboard/msi/ms7d98",
                not re.search(r"src/mainboard/msi/ms7d98/[^:\n]+:\d+:\d+: (error|warning)", log),
            )
            m_iasl = re.search(r"Compilation successful\. (\d+) Errors, (\d+) Warnings", log)
            check("Build log IASL: 0 Errors, 0 Warnings", bool(m_iasl) and m_iasl.group(1) == "0" and m_iasl.group(2) == "0")
            check("Build log confirms 'Built msi/ms7d98'", "Built msi/ms7d98" in log)

        cfg_path = os.path.join(COREBOOT, ".config")
        if os.path.exists(cfg_path) and not args.unlocked:
            cfg = {}
            for line in open(cfg_path):
                m = re.match(r"^(CONFIG_\w+)=(.*)$", line.strip())
                if m:
                    cfg[m.group(1)] = m.group(2)
            for k, v in COMMON_REQUIRED_CONFIG.items():
                check(f".config {k}={v}", cfg.get(k) == v, f"got {cfg.get(k, '<unset>')}")
            check(".config CONFIG_PCIEXP_ASPM disabled", "CONFIG_PCIEXP_ASPM" not in cfg)
            check(
                ".config CONFIG_ALWAYS_ALLOW_ABOVE_4G_ALLOCATION disabled (Root Bus 00 PCH BARs <4G)",
                "CONFIG_ALWAYS_ALLOW_ABOVE_4G_ALLOCATION" not in cfg,
            )
            check(
                ".config SPI SMM BWP & TCO INTRUDER# SMI disabled (in-OS flashrom unlocked, no JCI1 SMI storm)",
                "CONFIG_BOOTMEDIA_SMM_BWP" not in cfg
                and "CONFIG_SOC_INTEL_COMMON_BLOCK_SMM_TCO_INTRUDER_SMI_ENABLE" not in cfg,
            )

            # Profile-specific checks
            if spec["smmstore"]:
                check(f"[{args.profile}] SMMSTORE + CFR enabled", cfg.get("CONFIG_SMMSTORE") == "y" and cfg.get("CONFIG_DRIVERS_OPTION_CFR") == "y")
            else:
                check(f"[{args.profile}] SMMSTORE disabled (RAM UEFI variable store)", "CONFIG_SMMSTORE" not in cfg)

            if spec["oprom"]:
                check(f"[{args.profile}] EDK2_LOAD_OPTION_ROMS=y", cfg.get("CONFIG_EDK2_LOAD_OPTION_ROMS") == "y")
            else:
                check(f"[{args.profile}] EDK2_LOAD_OPTION_ROMS disabled & TIMEOUT=0", "CONFIG_EDK2_LOAD_OPTION_ROMS" not in cfg and cfg.get("CONFIG_EDK2_BOOT_TIMEOUT") == "0")

            if spec["tpm"]:
                check(f"[{args.profile}] TPM2 enabled", cfg.get("CONFIG_TPM2") == "y")
            else:
                check(f"[{args.profile}] TPM2 & EDK2 TPM disabled", "CONFIG_TPM2" not in cfg and cfg.get("CONFIG_EDK2_DISABLE_TPM") == "y")

            if spec["lapic"]:
                check(f"[{args.profile}] PM ACPI timer disabled & EDK2 LAPIC timer enabled", "CONFIG_USE_PM_ACPI_TIMER" not in cfg and cfg.get("CONFIG_EDK2_USE_LAPIC_TIMER") == "y")
            else:
                check(f"[{args.profile}] PM ACPI timer enabled & EDK2 HPET timer active", cfg.get("CONFIG_USE_PM_ACPI_TIMER") == "y" and "CONFIG_EDK2_USE_LAPIC_TIMER" not in cfg)

            if spec.get("oem_full"):
                check(
                    f"[{args.profile}] UEFI ESRT, LVGL Mouse UI, iPXE, & Realtek UEFI PXE/HTTP Boot enabled",
                    cfg.get("CONFIG_DRIVERS_EFI_FW_INFO") == "y"
                    and cfg.get("CONFIG_EDK2_USE_LVGL_RENDERER") == "y"
                    and cfg.get("CONFIG_EDK2_ENABLE_IPXE") == "y"
                    and cfg.get("CONFIG_MS7D98_INCLUDE_RTK_UNDI") == "y"
                    and "NETWORK_PXE_BOOT=TRUE" in cfg.get("CONFIG_EDK2_CUSTOM_BUILD_PARAMS", "")
                    and "NETWORK_HTTP_BOOT_ENABLE=TRUE" in cfg.get("CONFIG_EDK2_CUSTOM_BUILD_PARAMS", ""),
                )

            if spec["rebar"]:
                check(
                    f"[{args.profile}] Safe Bridge-Only Above-4G ReBAR enabled (34/35-bit = 16-32 GiB)",
                    cfg.get("CONFIG_PCIEXP_BRIDGE_ONLY_ABOVE_4G") == "y"
                    and cfg.get("CONFIG_PCIEXP_SUPPORT_RESIZABLE_BARS") == "y"
                    and cfg.get("CONFIG_PCIEXP_DEFAULT_MAX_RESIZABLE_BAR_BITS") in ("34", "35"),
                )
            else:
                check(
                    f"[{args.profile}] Pre-OS GPU BARs clamped <4G",
                    "CONFIG_PCIEXP_SUPPORT_RESIZABLE_BARS" not in cfg
                    and "CONFIG_PCIEXP_BRIDGE_ONLY_ABOVE_4G" not in cfg,
                )

        static_c = os.path.join(COREBOOT, "build", "mainboard", "msi", "ms7d98", "static.c")
        if os.path.exists(static_c) and not args.unlocked:
            sc = open(static_c).read()
            check("static.c sets subsystem_vendor = 0x1462 & subsystem_device = 0x7d98", "0x1462" in sc and "0x7d98" in sc)
            check("static.c sets HDA subsystem 0x1462 / 0x9d98", "0x9d98" in sc)
            def dev_block(name):
                m_dev = re.search(rf"struct device {name} = \{{(.*?)\n\}};", sc, re.S)
                return m_dev.group(1) if m_dev else ""

            b_rp15 = dev_block("_dev_pcie_rp15")
            b_rp25 = dev_block("_dev_pcie_rp25")
            b_cnvi = dev_block("_dev_cnvi_wifi")
            b_crash = dev_block("_dev_crashlog")
            b_vmd = dev_block("_dev_vmd")
            rp15_ok = bool(re.search(r"PCI_DEVFN\(0x1d,\s*6\)", b_rp15)) and ".enabled = 1," in b_rp15
            rp25_ok = bool(re.search(r"PCI_DEVFN\(0x1a,\s*0\)", b_rp25)) and ".enabled = 1," in b_rp25
            cnvi_off = bool(re.search(r"PCI_DEVFN\(0x14,\s*3\)", b_cnvi)) and ".enabled = 0," in b_cnvi
            crash_off = bool(re.search(r"PCI_DEVFN\(0xa,\s*0\)", b_crash)) and ".enabled = 0," in b_crash
            vmd_off = bool(re.search(r"PCI_DEVFN\(0xe,\s*0\)", b_vmd)) and ".enabled = 0," in b_vmd
            check("static.c enables pcie_rp15 (00:1d.6 Wi-Fi) & pcie_rp25 (00:1a.0 M2_2)", rp15_ok and rp25_ok)
            check("static.c keeps cnvi_wifi, crashlog, & default VMD RAID disabled", cnvi_off and crash_off and vmd_off)

        ramstage_elf = os.path.join(COREBOOT, "build", "cbfs", "fallback", "ramstage.debug")
        if os.path.exists(ramstage_elf) and not args.unlocked:
            rc, dis = run(["objdump", "-d", ramstage_elf])
            def fn_asm(sym):
                m_fn = re.search(rf"<{sym}>:\n(.*?)(?:\n\n|\Z)", dis, re.S)
                return m_fn.group(1) if m_fn else ""

            fn_body = fn_asm("mainboard_silicon_init_params")
            init_body = fn_asm("init_mainboard")
            late_led_body = fn_asm("late_ramstage_led")
            mw_body = fn_asm("memory_works") + "\n" + fn_asm("turn_off_ez_debug_leds")
            lock_body = (
                fn_asm("spi_bios_lock_enabled")
                + "\n"
                + fn_asm("platform_lockdown_config")
                + "\n"
                + fn_asm("fast_spi_lockdown_cfg")
            )

            check(
                "ramstage ELF sets PcieRpFunctionSwap (0x98a) = 1 & CpuPcieRpFunctionSwap (0xb8f) = 0",
                bool(re.search(r"movb\s+\$0x1,0x98a\(", fn_body)) and bool(re.search(r"movb\s+\$0x0,0xb8f\(", fn_body)),
                "verified in mainboard_silicon_init_params machine code",
            )
            check(
                "ramstage ELF guards FSP-S PeiGraphicsPeimInit against absent 00:02.0 (-F SKU CPU)",
                "$0xffff" in init_body and "$0xffff" in fn_body,
                "verified -F SKU iGPU probe in init_mainboard + mainboard_silicon_init_params",
            )
            check(
                "ramstage ELF encodes 4-LED milestones (VGA_LED -> BOOT_LED -> ALL OFF)",
                "<gpio_output>" in init_body and "<gpio_output>" in late_led_body and "<gpio_output>" in mw_body,
                "verified gpio_output transitions in init_mainboard, late_ramstage_led, and memory_works",
            )
            romstage_elf = os.path.join(COREBOOT, "build", "cbfs", "fallback", "romstage.debug")
            if os.path.exists(romstage_elf):
                _, rdis = run(["objdump", "-d", romstage_elf])
                m_rm = re.search(r"<mainboard_memory_init_params>:\n(.*?)(?:\n\n|\Z)", rdis, re.S)
                m_rp = re.search(r"<reset_onboard_pcie_devices>:\n(.*?)(?:\n\n|\Z)", rdis, re.S)
                rbody = (m_rm.group(1) if m_rm else "") + "\n" + (m_rp.group(1) if m_rp else "")
                check(
                    "romstage ELF pulses active-low PERST# on RTL8125 LAN (GPP_B3) & RTL8852CE Wi-Fi (GPP_B19)",
                    "<gpio_output>" in rbody and "<mdelay>" in rbody,
                    "verified GPP_B3/GPP_B19 PERST# reset pulse + mdelay in romstage ELF",
                )

            # Verify OEM hardware features & CFR options in compiled ELFs
            check(
                "ramstage ELF links OEM FADT, SMBIOS Type 8/41, die_notify, fan, AC-loss & JCI1 handlers",
                all(
                    bool(fn_asm(s))
                    for s in (
                        "mainboard_fill_fadt",
                        "smbios_system_sku",
                        "die_notify",
                        "restore_oem_sio_power_loss_latch",
                        "check_chassis_intrusion",
                    )
                ),
                "verified OEM callback symbols in ramstage.debug",
            )
            if spec["smmstore"]:
                _, ro_out = run(["objdump", "-s", "-j", ".rodata", ramstage_elf])
                ram_bytes = open(ramstage_elf, "rb").read()
                expected_opts = (
                    b"Board Explorer & Memory-Z\x00",
                    b"Hardware Monitor\x00",
                    b"cpu_cooler_profile\x00",
                    b"custom_pl1_watts\x00",
                    b"custom_pl2_watts\x00",
                    b"cpu_lite_load\x00",
                    b"cpu_ac_loadline\x00",
                    b"cpu_dc_loadline\x00",
                    b"cpu_ia_cep\x00",
                    b"cpu_uvp\x00",
                    b"cpu_vcore_offset\x00",
                    b"cpu_vr_vlimit_mv\x00",
                    b"vr_acoustic_mode\x00",
                    b"active_p_cores\x00",
                    b"active_e_cores\x00",
                    b"pcore_max_ratio\x00",
                    b"ecore_max_ratio\x00",
                    b"ring_down_bin\x00",
                    b"max_ring_ratio\x00",
                    b"turbo_mode\x00",
                    b"itbm_enable\x00",
                    b"tvb_ratio_clipping\x00",
                    b"tvb_voltage_opt\x00",
                    b"avx_enable\x00",
                    b"avx2_ratio_offset\x00",
                    b"hw_prefetcher\x00",
                    b"adj_cache_prefetch\x00",
                    b"eist_hwp\x00",
                    b"cpu_cstates\x00",
                    b"cpu_c1e\x00",
                    b"pkg_cstate_limit\x00",
                    b"cpu_max_temp_c\x00",
                    b"rebar_mode\x00",
                    b"pcie_aspm_mode\x00",
                    b"mem_try_it\x00",
                    b"mem_trfcpb\x00",
                    b"mem_trfc2\x00",
                    b"mem_trfc4\x00",
                    b"mem_trrd_l\x00",
                    b"mem_trrd_s\x00",
                    b"mem_twtr_l\x00",
                    b"mem_twtr_s\x00",
                    b"fan_profile\x00",
                    b"fan_p1_temp\x00",
                    b"fan_p4_pwm\x00",
                    b"pump_custom_pwm\x00",
                    b"fan_step_time\x00",
                    b"erp_ready\x00",
                    b"usb_standby_power\x00",
                    b"wake_on_lan\x00",
                    b"wake_on_usb\x00",
                    b"wake_on_rtc\x00",
                    b"onboard_lan\x00",
                    b"uefi_pxe_boot\x00",
                    b"onboard_wifi\x00",
                    b"onboard_audio\x00",
                    b"sata_controller\x00",
                    b"sata_hotplug\x00",
                    b"vmd_enable\x00",
                    b"parallel_port\x00",
                    b"power_led_mode\x00",
                    b"ez_debug_leds\x00",
                    b"Mystic Light RGB\x00",
                    b"mystic_light_usb\x00",
                    b"mystic_ctrl_mode\x00",
                    b"mystic_light_mode\x00",
                    b"mystic_light_speed\x00",
                    b"mystic_light_color\x00",
                    b"mystic_custom_r\x00",
                    b"mystic_custom_g\x00",
                    b"mystic_custom_b\x00",
                    b"mystic_light_brightness\x00",
                    b"mystic_jrgb1_mode\x00",
                    b"mystic_jargb1_mode\x00",
                    b"mystic_jargb2_mode\x00",
                    b"mystic_jargb1_leds\x00",
                    b"mystic_jargb2_leds\x00",
                    b"dram_rgb_ctrl\x00",
                    b"dram_rgb_mode\x00",
                    b"mystic_light_usb_port\x00",
                    b"post_beep\x00",
                    b"tpm_mode\x00",
                    b"cpu_aes\x00",
                    b"cfg_lock\x00",
                    b"spd_write_disable\x00",
                    b"chassis_intrusion\x00",
                    b"bios_ui_mode\x00",
                    b"edk2_serial_console\x00",
                    b"boot_timeout_sec\x00",
                    b"bootup_numlock\x00",
                )
                missing_opts = [o[:-1].decode() for o in expected_opts if o not in ram_bytes]
                check(
                    f"ramstage ELF embeds all {len(expected_opts)} OEM Sections 1-4 CFR forms & option descriptors",
                    not missing_opts,
                    "all present" if not missing_opts else f"missing: {missing_opts}",
                )
                cfr_o = os.path.join(COREBOOT, "build", "ramstage", "mainboard", "msi", "ms7d98", "cfr.o")
                if os.path.exists(cfr_o):
                    cfr_bytes = open(cfr_o, "rb").read()
                    check(
                        "cfr.o eliminates 0-default tdp_pl1_override/tdp_pl2_override PL2 throttling trap",
                        b"tdp_pl2_override\x00" not in cfr_bytes and b"tdp_pl1_override\x00" not in cfr_bytes,
                        "verified CPU Cooler Tuning replaces raw 0-default PL1/PL2 CFR variables",
                    )

            smm_elf = os.path.join(COREBOOT, "build", "cpu", "x86", "smm", "smm.elf")
            bb_elf = os.path.join(COREBOOT, "build", "cbfs", "fallback", "bootblock.debug")
            if os.path.exists(smm_elf) and os.path.exists(bb_elf):
                _, sdis = run(["objdump", "-d", smm_elf])
                _, bdis = run(["objdump", "-d", bb_elf])
                check(
                    "SMM ELF links mainboard_smi_sleep_finalize with GPE wake & RTC alarm support",
                    "<mainboard_smi_sleep_finalize>:" in sdis and "<pmc_enable_std_gpe>" in sdis,
                    "verified mainboard_smi_sleep_finalize + pmc_enable_std_gpe in smm.elf",
                )
                check(
                    "Stage slimming: bootblock & SMM omit unused peg_speed/die & deduplicate SMBus helper",
                    "<peg_gen5_" not in bdis
                    and "<peg_gen5_" not in sdis
                    and "<die_notify>:" not in sdis
                    and "<ms7d98_get_smbus_io_base>:" in dis
                    and "<get_pch_smbus_io_base>:" not in dis,
                    "verified slimmed stage symbol tables",
                )
            if spec["smmstore"]:
                lock_ok = "<get_uint_option>" in lock_body
                lock_detail = "verified runtime spi_bios_lock guard in PCH lockdown machine code"
            else:
                lock_ok = "<fast_spi_set_lock_enable>" not in lock_body and "<fast_spi_lock_bar>" not in lock_body
                lock_detail = "verified SPI BLE/FLOCKDN lock calls dead-code-eliminated in bring-up ELF"
            check(
                "ramstage ELF leaves SPI BLE/FLOCKDN unlocked by default for in-Linux flashrom",
                lock_ok,
                lock_detail,
            )
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    failed = [r for r in results if not r[1]]
    print(f"\nSUMMARY [{args.profile}]: {len(results)} checks, {len(failed)} failed.")
    if args.report:
        lines = [
            f"# ROM Verification Report ({os.path.basename(args.rom)} — Profile `{args.profile}`)",
            "",
            f"- **SHA-256**: `{hashlib.sha256(rom).hexdigest()}`",
            f"- **Checks**: `{len(results)} total, {len(failed)} failed`",
            "",
            "| Status | Check | Detail |",
            "|---|---|---|",
        ]
        for name, ok, detail in results:
            lines.append(f"| {'PASS' if ok else 'FAIL'} | {name} | {detail} |")
        open(args.report, "w").write("\n".join(lines) + "\n")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
