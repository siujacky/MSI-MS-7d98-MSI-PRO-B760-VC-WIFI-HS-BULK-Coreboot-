# Upstream Goodwill Contributions (`coreboot.org`, `board-status`, `flashrom.org`, `EDK2`, & `OpenRGB`)

All generic SoC/driver bugfixes, the dual-variant `MSI PRO B760-VC WIFI (DDR5)` mainboard port, live silicon `board-status` telemetry (`3.10 s` POST), `flashrom` Intel B760 tested status, generic `MrChromebox/edk2` & `LvglPkg` UI/boot-speed improvements, and the `OpenRGB` Mystic Light master-switch fix have been packaged cleanly (zero proprietary blobs, `checkpatch.pl` & `lint-stable` verified, DCO signed-off) and submitted upstream.

---

## 1. Upstream `coreboot` — Generic SoC & Fast-Boot Fixes (`review.coreboot.org`)

| Patch File | Live Gerrit Review | Subsystem | Summary |
|---|---|---|---|
| [`0001-soc-intel-alderlake-Guard-panel-poll-on-F-CPUs.patch`](0001-soc-intel-alderlake-Guard-panel-poll-on-F-CPUs.patch) | [`CB:98716`](https://review.coreboot.org/c/coreboot/+/98716) (`Verified +1`) | `soc/intel/alderlake` | Guards `wait_for_panel_power_cycle_done()` against `BAR0 = 0xffffffff` 32-bit pointer wraparound UB on 12th/13th/14th-Gen `-F` / `-KF` CPUs where `00:02.0` is fused off. |
| [`0002-soc-intel-alderlake-Map-PWROK-reset-on-PCH-S-GPP.patch`](0002-soc-intel-alderlake-Map-PWROK-reset-on-PCH-S-GPP.patch) | [`CB:98717`](https://review.coreboot.org/c/coreboot/+/98717) (`Verified +1`) | `soc/intel/alderlake` | Maps `PAD_RESET(PWROK) -> 0U << 30` alongside `RSMRST` in `rst_map_gpp[]` on 600/700-Series desktop PCH-S boards. |
| [`0003-soc-intel-common-block-power_limit-Fix-0-CFR-PL.patch`](0003-soc-intel-common-block-power_limit-Fix-0-CFR-PL.patch) | [`CB:98718`](https://review.coreboot.org/c/coreboot/+/98718) (`Verified +1`) | `soc/intel/common/block/power_limit` | Treats `0` ("Auto") CFR `tdp_pl1_override` / `tdp_pl2_override` values as "keep devicetree/SKU default" rather than silently throttling PL2 to `1.25 * TDP`. |
| [`0004-soc-intel-common-block-cpu-Use-6-bit-TCC-offset.patch`](0004-soc-intel-common-block-cpu-Use-6-bit-TCC-offset.patch) | [`CB:98719`](https://review.coreboot.org/c/coreboot/+/98719) (`Verified +1`) | `soc/intel/common/block/cpu` | Widens `MSR_TEMPERATURE_TARGET[29:24]` TCC activation offset mask from legacy 4-bit (`0..15 C`) to full 6-bit (`0..63 C`). |
| [`0005-drivers-uart-Skip-8250-TX-when-RS-232-is-idle.patch`](0005-drivers-uart-Skip-8250-TX-when-RS-232-is-idle.patch) | [`CB:98720`](https://review.coreboot.org/c/coreboot/+/98720) (`Verified +1`) | `drivers/uart` | Adds opt-in `CONFIG_DRIVERS_UART_8250IO_SKIP_TX_WHEN_UNPLUGGED` to skip 115,200-baud TX busy-wait when an internal RS-232 header has no peer connected (`15.78 s -> 3.13 s` POST while keeping `CBMEM` logs 100% intact). |

---

## 2. Upstream `coreboot` — Dual-Variant `mb/msi/ms7d98` DDR5 Port & `board-status`

Submitted as a non-breaking dual-variant series keeping `BOARD_MSI_MS7D98` (`PRO B760-P WIFI DDR4`) building identically while adding `BOARD_MSI_PRO_B760_VC_WIFI` (`PRO B760-VC WIFI`, PCB Rev 2.0 DDR5), with `ms7d98` maintainer **Alicja Michalska `<ahplka19@gmail.com>`** added as Gerrit reviewer:

| Patch File / Artifact | Live Gerrit Review | Repository | Summary |
|---|---|---|---|
| [`0006-mb-msi-ms7d98-Add-PRO-B760-VC-WIFI-DDR5-variant.patch`](0006-mb-msi-ms7d98-Add-PRO-B760-VC-WIFI-DDR5-variant.patch) | [`CB:98722`](https://review.coreboot.org/c/coreboot/+/98722) | `coreboot` | Adds `BOARD_MSI_PRO_B760_VC_WIFI` (DDR5 2DPC, 1024-byte SPD5118 hubs, 282-pad DDR5 GPIO table, `overridetree_b760_vc.cb`, `GPP_B3`/`GPP_B19` `PERST#` sequencing for RTL8125 2.5GbE & RTL8852CE Wi-Fi 6E, NCT6687D-W DDR5 pin mux/AC-loss/ErP/Power-LED/wake init, and runtime `-F` SKU iGPU guard). |
| [`0007-mb-msi-ms7d98-Add-DDR5-memory-tuning-Gen5-guard-and-.patch`](0007-mb-msi-ms7d98-Add-DDR5-memory-tuning-Gen5-guard-and-.patch) | [`CB:98723`](https://review.coreboot.org/c/coreboot/+/98723) | `coreboot` | Adds 2-boot CMOS memory/Lite-Load recovery watchdog (`0xf0..0xfb`), opt-in `PCI_E1` Gen5 trial with CMOS link-degradation fallback (`0xfc..0xff`), and live NCT6687D-W Hardware Monitor & Board Explorer CFR setup forms. |
| `msi/ms7d98/26.12-202-ga080674e1f/2026-12-31T09_42_29Z` | [`CB:98724`](https://review.coreboot.org/c/board-status/+/98724) | `board-status` | Live boot status (`cbmem -1`, `cbmem -t` **`3.10 s`**, `dmesg`, `cbfs.txt`, `config.txt`, `revision.txt`) captured from clean non-`-dirty` commit `a080674e1f` (`CB:98723`) on real `MSI PRO B760-VC WIFI HS BULK` hardware. |

---

## 3. Ecosystem Contributions (`flashrom`, `MrChromebox/edk2`, `LvglPkg`, & `OpenRGB`)

| Project | Live Review / Pull Request | Local Patch | Summary |
|---|---|---|---|
| **`flashrom.org`** | [`CB:98721`](https://review.coreboot.org/c/flashrom/+/98721) (`Verified +1`, `Code-Review +2`) | [`../upstream-flashrom/0001-chipset_enable-Mark-Intel-B760-as-tested-DEP.patch`](../upstream-flashrom/0001-chipset_enable-Mark-Intel-B760-as-tested-DEP.patch) | Marks Intel B760 PCH (`8086:7a06`) as `DEP` (tested for internal SPI read/erase/write/verify). |
| **`MrChromebox/edk2`** | [`PR #53`](https://github.com/MrChromebox/edk2/pull/53) | `PlatformBootManagerLib` | Programs `IA32_PAT` (`PA5 = WC`) and remaps PCI GOP framebuffers to Write-Combining via `CpuPageTableLib` (`EFI_MEMORY_WC`, independent of `PcdCpuDisableMtrrProgramming`) so 1080p/4K LVGL and text rendering runs at full PCIe burst bandwidth on discrete GPUs. |
| **`MrChromebox/edk2`** | [`PR #54`](https://github.com/MrChromebox/edk2/pull/54) | `CfrSetupMenuDxe` + `DeviceManagerUiLib` | Splits top-level coreboot `CB_TAG_CFR_OPTION_FORM` categories into dedicated HII sub-forms (`0x0100..0x010F`), walks 4-hop transitive CFR dependencies, and promotes populated categories directly into `System Configuration`. |
| **`MrChromebox/edk2`** | [`PR #55`](https://github.com/MrChromebox/edk2/pull/55) | `PlatformBootManagerLib` | Auto-detects active RS-232 peers (`CTS/DSR/DCD` or RX FIFO data after asserting `DTR | RTS`, with optional `edk2_serial_console` CFR override) before attaching 115,200-baud `TerminalDxe` to `ConOut`. |
| **`MrChromebox/LvglPkg`** | [`PR #1`](https://github.com/MrChromebox/LvglPkg/pull/1) | `LvglDisplayEngineDxe` | Drops `gEfiGraphicsOutputProtocolGuid` from `Depex` so `CustomizedDisplayLib` links cleanly on discrete-GPU systems whose GOP is installed by PCI Option ROMs during BDS. |
| **`OpenRGB`** | [`siujacky/OpenRGB:msi-185-master-led-switch`](https://gitlab.com/siujacky/OpenRGB/-/tree/msi-185-master-led-switch) | [`../upstream-openrgb/0001-MSIMotherboard185Controller-Enable-Report-0x01-maste.patch`](../upstream-openrgb/0001-MSIMotherboard185Controller-Enable-Report-0x01-maste.patch) | Queries HID Report `0x01` `0xBA` and sends `0xBB` (`byte[6] = 0x01`) on first `Update()` so MSI 185-byte Mystic Light MCUs (`1462:7D98`) light up reliably when factory flash defaults master output to `0x00`. |
