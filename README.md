# Coreboot + EDK2 UEFI Firmware for MSI PRO B760-VC WIFI HS BULK (`MS-7D98` v2.0, DDR5)

Clean-room **coreboot (`26.12`) + EDK2 UEFI Payload (LVGL Graphical Mouse UI + Classic Serial/Text UI)** firmware port for the **MSI PRO B760-VC WIFI HS BULK (`MS-7D98` PCB Rev 2.0, DDR5)** desktop motherboard — featuring **`~3.1–3.4 s` warm POST**, **unlocked `PCI_E1` PCIe 5.0 x16 (`32 GT/s` — free 2x bandwidth upgrade over stock MSI BIOS!)**, **`0` `cbmem` / `dmesg` / `AER` errors**, full OEM Click BIOS 5 hardware feature parity, Dual-GPU Above-4G Resizable BAR + SR-IOV, integrated **Intel PTT (`fTPM 2.0`)**, dual-DIMM **`spd5118` DDR5 thermal sensors**, and native **Mystic Light USB (`1462:7d98`) + DDR5 DRAM SMBus RGB (`0x70..0x77` G.Skill Trident Z / Trident Z5 / ENE 6K5830)** control with real-time BIOS Setup preview.

> [!TIP]
> **Free Hardware Upgrade Unlocked — Full PCIe 5.0 x16 (`32 GT/s`, ~63 GB/s Each Way) on `PCI_E1`!**
> Stock MSI BIOS (`E7D98IMS.C31` / `C.70`) artificially locks the top CPU x16 slot (`PCI_E1`, `00:01.0` PEG010) to **PCIe 4.0 x16 (`16 GT/s`, ~31.5 GB/s)**, even though 12th/13th/14th-Gen Intel Alder Lake & Raptor Lake CPUs route 16 native PCIe 5.0 lanes directly from the CPU die and MSI's own `C.70` image ships Intel's `hsphy_gen5.bin` Gen 5 PHY firmware.
> - **2x Host-to-GPU Bandwidth Unlocked:** Verified live on **`MS-7D98` v2.0 + `Intel Core i7-14700F` + `NVIDIA GeForce RTX 5070` (`01:00.0`, `16 GiB` ReBAR + SR-IOV) + `NVIDIA GeForce RTX 4060` (`04:00.0`, `8 GiB` ReBAR)** training cleanly at **`Speed 32GT/s, Width x16` (`PCIe Gen 5 x16`)** in **`3.43 s` POST** with **`0` PCIe AER correctable/uncorrectable/fatal errors** — doubling CPU-to-VRAM bandwidth for large LLM loading, `>12 GB` VRAM offloading, and multi-GPU tensor DMA!
> - **Automatic Gen 4 Hardware Safety Net (`peg_speed.c`):** Ships at vendor-default `Gen4` out of the box. Enable **`PCI_E1 (x16 Slot) Maximum Speed -> Gen5, fall back to Gen4`** either in BIOS Setup (`System Configuration -> Performance`) or directly from Linux in `< 1 s` via `sudo python3 tools/ms7d98_bios_config.py set peg_gen5 1` — if a board or riser cable ever lacks `32 GT/s` signal margin, the CMOS watchdog (`0xFC..0xFF`) automatically falls back to safe **PCIe 4.0 (`16 GT/s`)** on the next boot without touching DDR5 settings or needing a CMOS reset.

> [!CAUTION]
> **1.8 V SPI Flash Hardware Warning (`Macronix MX25U25635F` / `Winbond W25Q256JWFQ`):**
> The onboard 32 MiB SOIC-8 / WSON-8 SPI flash operates at **`1.8 V` ONLY**. When first flashing with an external programmer (such as XGecu T48), **unplug ATX AC power**, select the **`MX25U25635F @ 1.8V`** or **`W25Q256JW @ 1.8V`** profile (**NEVER** a `3.3 V` `JV` / `FV` / `25L` profile), and always splice onto your board's own dual-verified backup dump with [`tools/assemble_image.py`](tools/assemble_image.py) so your board's factory `SI_DESC` + `SI_ME` (`0x00000000..0x00ffffff`) is preserved. Once coreboot boots Linux, future updates run internally in ~15 seconds via [`tools/ms7d98_mflash_and_erase.sh`](tools/ms7d98_mflash_and_erase.sh) — no external programmer needed.

---

## Live Hardware & Boot-Speed Benchmark

Verified on two physical **MSI PRO B760-VC WIFI HS BULK (`MS-7D98` v2.0, DDR5)** systems — including a Dual-GPU production workstation with **Intel Core i7-14700F** (20C/28T), **32 GiB Dual-Channel DDR5**, **NVIDIA GeForce RTX 5070** (**PCIe 5.0 x16 `32 GT/s`**, `16 GiB` ReBAR @ `0x7800000000` + 64-bit SR-IOV VF BARs) + **NVIDIA GeForce RTX 4060** (PCIe 4.0 x4 `16 GT/s`, `8 GiB` ReBAR @ `0x7400000000`), **NVMe SSD**, **Realtek `RTL8125` 2.5GbE**, and **Realtek `RTL8852CE` Wi-Fi 6E**:

| Benchmark Metric (`cbmem -t` & Wall-Clock SSH Reboot) | Unoptimized Baseline | Current `v11` (`main`) | Speedup |
|---|---|---|---|
| **Coreboot Total POST (`cbmem -t`)** | `15.78 s` (`15,776,967 us`) | **`3.13 s` (`3,131,596 us`)** | **`5.04x` faster (`-12.65 s`)** |
| **`selfboot jump` into 64-bit EDK2 UEFI Payload** | `16.12 s` | **`3.48 s`** | **`-12.64 s`** |
| `BS_DEV_RESOURCES` (`40:device configuration`) | `2,063 ms` | **`3.8 ms`** | **`542x` faster** |
| `BS_DEV_ENABLE` (28-thread MTRR sync) | `2,750 ms` | **`10.6 ms`** | **`259x` faster** |
| `BS_DEV_INIT_CHIPS` + `BS_DEV_INIT` | `4,515 ms` | **`160.7 ms`** | **`28x` faster** |
| `BS_WRITE_TABLES` (ACPI / SMBIOS / coreboot tables) | `2,038 ms` | **`61.7 ms`** | **`33x` faster** |
| **UEFI Boot Splash Hotkey Window (`efibootmgr`)** | `3 s` | **`1 s`** (configurable `0–10 s`) | **`-2.00 s`** |
| **Full End-to-End Linux Reboot (`systemctl reboot` -> SSH)** | `39.0 s` | **`23.9 s`** | **`-15.1 s` (`38.7%` faster)** |
| **`cbmem -1` RAM Debug Console Retention** | `2,207` lines | **`2,183` lines (`100%` kept)** | Zero lost diagnostics |

---

## Feature Matrix (`v11` Production Firmware)

All hardware configuration pages appear **directly under `System Configuration`** (no double-nested wrapper menus; accessible at POST via **`DEL`**, **`F2`**, **`F11`**, **`ESC`**, or **`Down`**):

| `System Configuration` Page | Key Features |
|---|---|
| **`Board Explorer & Memory-Z`** | Live CPU brand/CPUID/microcode, **P-Turbo & E-Turbo multipliers**, RAPL PL1/PL2, Dual-Channel DDR5 summary + per-DIMM `DIMMA1/A2/B1/B2` SPD & **live `SPD5118` temperature readout**, **live SMBus DRAM RGB module detection (`0x70..0x77`)**, live PCIe link speed/width on `PCI_E1`, `M2_1`, `M2_2`, `PCI_E2..5`, `2.5GbE`, `M2_3` Wi-Fi, HDA Audio, TPM (`PTT 2.0` / `dTPM 2.0`), ReBAR cap, VMD, and `SATA5..8` |
| **`Hardware Monitor`** | Live CPU DTS & PECI temperatures + TjMax, System/VRM/PCH/Aux sensors, **live JEDEC `SPD5118` DDR5 DIMM temperatures (`0.25 C` precision)**, calibrated `Vcore` / `VCCSA` / `DRAM VDD` / `+12V` / `+5V` / `+3.3V` rails, live RPM & PWM % across `CPU_FAN1`, `PUMP_FAN1`, `SYS_FAN1..5`, preset & custom 4-point Smart Fan IV curves |
| **`Performance`** | `CPU Cooler Tuning` (`Boxed 65W`, `Tower Air 253W`, `Water 4095W`, `Custom PL1/PL2`), **`CPU Lite Load`** (Modes `1–18` + Custom AC/DC mOhm Loadline), `IA CEP`, `UVP`, Core/E-Core VF voltage offset (`-150..+50 mV`), `Active P/E-Cores`, **`P-Core` / `E-Core` / `Ring` Max Ratio Limits**, `Ring Down-Bin`, `Turbo`, **`ITBM 3.0`**, **`TVB` Ratio Clipping & Voltage Opt**, **`AVX/AVX2` & `AVX2 Ratio Offset`**, **`L2 Hardware` & `Adjacent Cache Line` Prefetchers (`MSR 0x1A4`)**, `Energy Efficient Turbo`, `EIST/HWP`, `C-States`, `TCC` limit (`70–100 C`), **runtime `PCIe Resizable BAR` (`Auto 32G` / `16G` / `8G` / `Disabled`)**, `PCI_E1` Gen5 trial with automatic Gen4 fallback, per-slot `PCI_E3` / `M2_1` / `M2_2` Gen1..Gen4 speed caps, `PCIe ASPM` |
| **`Memory`** | XMP 3.0 Profile 1/2, **9 `"Memory Try It!"` DDR5 presets** (`DDR5-4800` .. `DDR5-6400`), custom primary & secondary sub-timings (`tCL`, `tRCD/tRP`, `tRAS`, `tRFCpb/2/4`, `tREFI`, `tCWL`, `tFAW`, `tRRD_L/S`, `tWTR_L/S`, `tRTP`, `tWR`), `VDD`/`VDDQ`/`VPP` voltage tuning, 2-boot CMOS watchdog recovery to safe DDR5-3600 |
| **`Devices & LEDs`** | Onboard `RTL8125` 2.5GbE toggle + opt-in UEFI IPv4/IPv6 PXE & HTTP Boot (always-ready `iPXE` included), 4-mode `RTL8852CE` Wi-Fi/Bluetooth control, HDA Audio, SATA, Hot-Plug & `SATA ALPM`, opt-in `Intel VMD RAID (00:0e.0)`, `JFP1` Power LED behavior, `EZ Debug LEDs`, POST beep |
| **`Mystic Light RGB`** | Zero-flash-wear **live LED preview while editing** across **both onboard Mystic Light (`1462:7d98`) and SMBus DDR5/DDR4 RGB RAM (`0x70..0x77` G.Skill Trident Z / Trident Z5 / ENE 6K5830)**: Master On/Off (`01 B0`/`01 BB`), `Sync All` / `Independent Per-Header` (`JRGB1`, `JARGB_V2_1`, `JARGB_V2_2`) / **`DRAM RGB Lighting Control`** (`Sync with Mystic Light` / `Independent DRAM RGB` / `OS Controlled` for G.Skill & OpenRGB), Rainbow Flow, Chase Fade, Rainbow Chase, Static, Breathing, Color Cycle, Flashing, Off, speed, brightness, 8 presets + Custom `0–255` R/G/B, `1–240` ARGB LED counts |
| **`Power`** | AC Power Loss (`Power Off`, `Power On`, `Last State` via `NCT6687D`), `ErP Ready` (`< 0.5 W` S4/S5), USB Standby Power, Wake-on-LAN/PCIe, Wake-on-USB, scheduled RTC Alarm wake |
| **`Platform`** | `BIOS Setup Interface Style` (`LVGL Graphical Mouse UI` with auto serial fallback or `Classic Fast Text UI`), `Serial Console (JCOM1) Mode` (`Auto` / `Always` / `Disabled`), `Boot Menu Prompt Timeout` (`0–10 s`, default `1 s`), `Bootup NumLock State`, `PCH TCO Hardware Watchdog`, CSME state, 8254 timer, Intel VT-d |
| **`Integrated Graphics`** | Automatic `-F`/`-KF` iGPU-absent guard, iGPU enable/disable, DVMT Pre-Allocated memory, Aperture size |
| **`Security`** | **`Trusted Computing (TPM 2.0)`** (`Intel PTT` integrated CSME fTPM 2.0 default, `Discrete TPM 2.0` on `JTPM1`, or `Disabled`), `Intel Virtualization (VMX / VT-x)`, **`CPU AES-NI`**, Intel TME, **`CFG Lock (MSR 0xE2)`**, `SPI BIOS Write Lock` (`BLE=0` default for in-Linux `flashrom`), **`SMBus DDR5 SPD Write Lockdown`** (default unlocked for dual-DIMM Linux `spd5118` thermal sensors & G.Skill / OpenRGB SMBus lighting), `JCI1` Chassis Intrusion sensor & latch reset |
| **`BIOS Profiles & Factory Reset`** | **3 persistent `SMMSTORE` flash profile slots** (`Save` / `Load` / `Clear` with RTC timestamp across all writable BIOS settings) + one-click **`Restore All BIOS Categories to Factory Optimized Defaults`** |
| **`Graphical UI & Boot Splash`** | LVGL display scale (`Auto`, `1x`, `1.5x`, `2x`), x64 `IA32_PAT` Write-Combining GOP framebuffer acceleration, Boot Splash logo enable/custom image |

---

## Reproducible Clean Build (Zero Proprietary Blobs in Git)

This repository contains **zero proprietary vendor binaries** and **zero board-specific SPI dumps**. All required vendor blobs (`descriptor.bin`, `me.bin`, `hsphy_gen5.bin`, `vbt.bin`, `RtkUndiDxe.efi`) are extracted deterministically from MSI's official public `7D98vC7.zip` (`E7D98IMS.C70`) archive and verified by SHA-256.

### 1. Run Standalone Firmware Unit Tests (`116` Assertions)

```bash
bash tests/run_unit_tests.sh
```

### 2. Extract & Verify Vendor Blobs from Official MSI `7D98vC7.zip`

Download `7D98vC7.zip` (`BIOS C.70`, `E7D98IMS.C70` SHA-256 `042a7292b1c156faffca1cde7bc1a4e6937578f76d092adb3a8f4e5c5aecdae9`) from MSI's support page for **PRO B760-VC WIFI HS BULK**, then run:

```bash
python3 tools/extract_blobs_from_msi_c70.py /path/to/7D98vC7.zip
```

### 3. Overlay onto Upstream Coreboot & Build

```bash
bash tools/apply_to_coreboot.sh ./coreboot
cd coreboot
make crossgcc-i386 CPUS=$(nproc)   # first time only, if coreboot toolchain is not yet built
make olddefconfig
make -j$(nproc)
```

### 4. Splice onto Your Board's Own Dual-Verified 32 MiB SPI Backup (First-Time T48 Flash)

Read your board's factory 1.8 V SPI chip **twice** with your external programmer (`dump1.bin`, `dump2.bin`), then splice the new `SI_BIOS` (`0x01000000..0x01ffffff`) while keeping your board's exact `0x00000000..0x00ffffff` (`SI_DESC` + `SI_ME`) untouched:

```bash
python3 tools/assemble_image.py \
  --coreboot coreboot/build/coreboot.rom \
  --out ms7d98_spliced_to_flash.rom \
  dump1.bin dump2.bin
```

For subsequent updates from inside Linux (preserving trained DDR5 `RW_MRC_CACHE` and `SMMSTORE` BIOS settings):

```bash
sudo ./tools/ms7d98_mflash_and_erase.sh flash ms7d98_spliced_to_flash.rom
```

### 5. Toggle BIOS Setup Options Live from Linux (Including Free PCIe 5.0 x16 Upgrade!)

Inspect or update any coreboot BIOS Setup (`SMMSTORE` CFR) setting directly from Linux without entering the BIOS UI during reboot:

```bash
# List all 169 active BIOS Setup options and their current values:
sudo python3 tools/ms7d98_bios_config.py list

# Enable the free PCIe 5.0 x16 (32 GT/s) upgrade on PCI_E1 (with automatic Gen4 fallback):
sudo python3 tools/ms7d98_bios_config.py set peg_gen5 1
sudo reboot

# After reboot, verify 32GT/s x16 link speed and 0 PCIe AER errors:
sudo lspci -s 01:00.0 -vv | grep -E "LnkSta:|UESta:|CESta:"
cat /sys/bus/pci/devices/0000:00:01.0/aer_rootport_total_err_*
```

See [`docs/FLASHING_AND_RECOVERY.md`](docs/FLASHING_AND_RECOVERY.md) for complete 1.8 V T48 `JTPM1` wiring, Winbond `W25Q256JW` / Macronix `MX25U25635F` auto-detection, 4-LED POST diagnostics, and recovery procedures, or paste [`docs/AI_T48_FLASHING_PROMPT.md`](docs/AI_T48_FLASHING_PROMPT.md) directly into an AI coding agent to run the T48 flash workflow safely.

---

## Standalone Browser WebHID Mystic Light RGB Configurator

Configure `JRGB1` (12 V 4-pin), `JARGB_V2_1` (5 V ARGB), and `JARGB_V2_2` (5 V ARGB) live from Linux without installing heavy daemon software:

```bash
sudo cp webhid/60-msi-mystic-light-webhid.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
```

Open [`webhid/mystic_light_webhid.html`](webhid/mystic_light_webhid.html) in Chromium, Chrome, Edge, or Brave and click **Connect Mystic Light (`1462:7d98`)**. Full USB HID protocol documentation is in [`docs/MYSTIC_LIGHT_PROTOCOL.md`](docs/MYSTIC_LIGHT_PROTOCOL.md).

---

## Upstream Coreboot & Ecosystem Contributions (`review.coreboot.org` & GitHub)

All generic bugfixes, the dual-variant `mb/msi/ms7d98` DDR5 port, live `board-status` (`3.10 s` POST), `flashrom` B760 tested status, generic `MrChromebox/edk2` & `LvglPkg` PRs, and `OpenRGB` Mystic Light fix have been submitted upstream:

- **Coreboot (`review.coreboot.org`):** [`CB:98716`](https://review.coreboot.org/c/coreboot/+/98716), [`CB:98717`](https://review.coreboot.org/c/coreboot/+/98717), [`CB:98718`](https://review.coreboot.org/c/coreboot/+/98718), [`CB:98719`](https://review.coreboot.org/c/coreboot/+/98719), [`CB:98720`](https://review.coreboot.org/c/coreboot/+/98720), [`CB:98722`](https://review.coreboot.org/c/coreboot/+/98722) (`mb/msi/ms7d98` DDR5 variant), [`CB:98723`](https://review.coreboot.org/c/coreboot/+/98723) (DDR5 memory tuning, Gen5 guard, & CFR)
- **Coreboot `board-status`:** [`CB:98724`](https://review.coreboot.org/c/board-status/+/98724) (`msi/ms7d98/26.12-202-ga080674e1f/2026-12-31T09_42_29Z`)
- **Flashrom (`review.coreboot.org`):** [`CB:98721`](https://review.coreboot.org/c/flashrom/+/98721) (`chipset_enable: Mark Intel B760 as tested (DEP)`)
- **MrChromebox `edk2` & `LvglPkg`:** [`edk2#53`](https://github.com/MrChromebox/edk2/pull/53) (x64 PAT + `CpuPageTableLib` GOP Write-Combining), [`edk2#54`](https://github.com/MrChromebox/edk2/pull/54) (Flattened CFR category sub-forms), [`edk2#55`](https://github.com/MrChromebox/edk2/pull/55) (Auto-detect RS-232 serial console), [`LvglPkg#1`](https://github.com/MrChromebox/LvglPkg/pull/1) (Option-ROM dGPU Depex)
- **OpenRGB:** [`siujacky/OpenRGB:msi-185-master-led-switch`](https://gitlab.com/siujacky/OpenRGB/-/tree/msi-185-master-led-switch)

Full details and exported patches are in [`upstream-coreboot/UPSTREAM_CONTRIBUTION_GUIDE.md`](upstream-coreboot/UPSTREAM_CONTRIBUTION_GUIDE.md).

---

## License

- Coreboot mainboard sources, SoC/driver patches, verification suite, tools, and WebHID app: **`GPL-2.0-only`**
- EDK2 `UefiPayloadPkg` & `LvglPkg` patches (`patches/edk2/`): **`BSD-2-Clause-Patent`**
