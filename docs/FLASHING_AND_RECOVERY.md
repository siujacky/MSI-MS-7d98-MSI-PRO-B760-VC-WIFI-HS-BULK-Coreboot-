# Flashing, `JTPM1` Pinout, 4-LED POST Diagnostics, & Recovery Guide (`MS-7D98` v2.0 DDR5)

> **Using an AI coding agent with your XGecu T48?** Paste the ready-made prompt in [`docs/AI_T48_FLASHING_PROMPT.md`](AI_T48_FLASHING_PROMPT.md).

## 1. Critical 1.8 V External SPI Flash Safety (First-Time T48 Flash Only)

- **Motherboard:** MSI PRO B760-VC WIFI HS BULK (`MS-7D98` PCB Rev 2.0, DDR5)
- **SPI Flash IC (`U42`, SOIC-8 208-mil above `JTPM1`):**
  - `Winbond W25Q256JWFQ` (`JEDEC ID: EF 60 19`, T48 profile `W25Q256JW@SOIC8`), **OR**
  - `Macronix MX25U25635F` (`JEDEC ID: C2 25 39`, T48 profile `MX25U25635F@SOIC8`)
  - Both variants are **`32 MiB` (`33,554,432` bytes), STRICTLY `1.8 V` (`1.65 V – 1.95 V`) ONLY**.

### `JTPM1` (2.0 mm Pitch) 6-Wire SPI Pinout & `U42` Orientation
On `MS-7D98`, chip `U42` sits directly above `JTPM1` with **Chip Pin 1 (`CS#` dot) at the BOTTOM-RIGHT corner**:

| `JTPM1` Header Pin | SPI Signal | `U42` SOIC-8 Pin | XGecu T48 8-Pin ZIF Adapter Pin (`8P` at lever end) |
|---:|---|---:|---:|
| **Pin 5** (bottom row, col 3) | **`CS#`** (Chip Select) | **Pin 1** (bottom-right) | **Pin 1** |
| **Pin 3** (bottom row, col 2) | **`MISO`** (`DO / IO1`) | **Pin 2** | **Pin 2** |
| *(onboard pull-up)* | `WP#` (`IO2`) | Pin 3 | Pin 3 *(leave open; uncheck Pin Detect in Xgpro)* |
| **Pin 7** (bottom row, col 4) | **`GND`** (Ground) | **Pin 4** (top-right) | **Pin 4** |
| **Pin 4** (top row, col 2) | **`MOSI`** (`DI / IO0`) | **Pin 5** (top-left) | **Pin 5** |
| **Pin 6** (top row, col 3) | **`CLK`** (Serial Clock) | **Pin 6** | **Pin 6** |
| *(onboard pull-up)* | `HOLD# / RESET#` (`IO3`) | Pin 7 | Pin 7 *(leave open; uncheck Pin Detect in Xgpro)* |
| **Pin 1** (bottom row, col 1) | **`VCC (1.8 V)`** | **Pin 8** (bottom-left) | **Pin 8** |

### Mandatory Checklist Before Connecting XGecu T48 / Clip / `JTPM1`
1. **Unplug the ATX AC power cord** from the PSU and press the case power button for 5 seconds to discharge standby rails (`+5VSB` / `+3.3VSB` must be completely off).
2. Explicitly select **`W25Q256JW @ 1.8V`** or **`MX25U25635F @ 1.8V`** in `minipro` / `Xgpro` (**NEVER** select a `3.3 V` `JV`, `FV`, `BV`, `DV`, or `25L25635F` part). `./tools/flash_t48.sh` hard-blocks all `3.3 V` profiles and auto-detects `W25Q256JW` vs `MX25U25635F` at `1.8 V`.
3. Read the entire 32 MiB chip **twice** and verify both reads are 100% bit-for-bit identical (`sha256sum`) + valid IFD (`0x0FF0A55A`) before erasing or writing anything:
   ```bash
   ./tools/flash_t48.sh --backup-only
   ```
4. Splice the built `coreboot.rom` (`SI_BIOS` `0x01000000..0x01ffffff`) onto your board's verified backup so your board's factory `SI_DESC` and `SI_ME` (`0x00000000..0x00ffffff`) remain byte-for-byte intact, write to flash, and run an independent full 32 MiB post-write readback check:
   ```bash
   # Automated 2x backup + splice + write + post-write 32 MiB readback verify:
   ./tools/flash_t48.sh --yes

   # Or manual splice if programming with Windows Xgpro:
   python3 tools/assemble_image.py \
     --coreboot coreboot/build/coreboot.rom \
     --out ms7d98_spliced_coreboot_to_flash.rom \
     chip_read_1.bin chip_read_2.bin
   ```
5. **Disconnect the T48 completely from `JTPM1` / `U42`**, then reconnect AC power and power on.

---

## 2. Fast In-Linux BIOS Updates (No External Programmer Needed)

Once running coreboot on Linux (`SPI BIOS Write Lock = Disabled` by default, `BLE=0`), update the `SI_BIOS` region internally in ~15 seconds while automatically preserving your trained DDR5 `RW_MRC_CACHE` (no 60-second memory retrain!) and your saved `SMMSTORE` BIOS Setup settings:

```bash
sudo ./tools/ms7d98_mflash_and_erase.sh status
sudo ./tools/ms7d98_mflash_and_erase.sh flash ms7d98_spliced_coreboot_to_flash.rom
sudo systemctl reboot
```

After reboot, verify all PCIe links, Above-4G GPU ReBAR, RAPL power limits, `cbmem -t` boot speed, and SPI write access:

```bash
sudo ./tools/in_linux_postboot_check.sh
```

You can also inspect or toggle BIOS Setup (`SMMSTORE` CFR) options — such as enabling the **`PCI_E1` PCIe 5.0 x16 (`32 GT/s`)** upgrade (`peg_gen5 = 1`) on PCIe 5.0 GPUs like RTX 5070/5080/5090 — directly from Linux:

```bash
sudo python3 tools/ms7d98_bios_config.py get peg_gen5
sudo python3 tools/ms7d98_bios_config.py set peg_gen5 1
```

---

## 3. Onboard 4-LED (`EZ Debug LED`) Hardware POST Milestones

| EZ Debug LED | Color | Firmware Stage | Expected Timing |
|---|---|---|---|
| **1. `CPU`** | Red | Pre-bootblock CPU reset & microcode FIT load | `< 0.1 s` |
| **2. `DRAM`** | Yellow | `romstage` + Intel FSP-M DDR5 training (`MrcFastBoot` cache on warm boots) | `~45–90 s` first cold boot; **`~1.4 s` warm boot** |
| **3. `VGA`** | White | Early `ramstage`: `HSPHY` load, `FSP-S` silicon init, PCIe & GPU BAR allocation | `~0.8 s` |
| **4. `BOOT`** | Green | Late `ramstage`: HDA, SMM, ACPI/SMBIOS/CFR tables, payload LZMA decompress, CSME EOP | `~0.9 s` |
| **ALL 4 OFF** | Off | Handed off to **64-bit EDK2 UEFI Payload** -> booting Linux | At **`~3.34 s`** (`cbmem -t`) |

---

## 4. Automatic 2-Boot Overclocking / Undervolting Watchdog Recovery

- Intel PTT 1-shot transition state (`0xEC..0xEF`), DDR5/CPU OC training state (`0xF0..0xFB`), and `PCI_E1` Gen5 trial state (`0xFC..0xFF`) are tracked in upper CMOS Bank 1 (leaving standard RTC/CMOS `0x00..0xEB` completely untouched).
- If the system fails to complete POST twice in a row:
  - `PCI_E1` Gen5 automatically falls back to **PCIe Gen4** without blaming RAM.
  - Aggressive `CPU Lite Load` undervolts and CPU ratio overrides automatically bypass back to **Intel default settings**.
  - DDR5 automatically falls back to **Safe DDR5-3600 (Gear 2, 2N)** (and **DDR5-3200 Gear 2, 2N** after 4 failed boots) and displays a recovery banner on the `Memory` Setup page.
