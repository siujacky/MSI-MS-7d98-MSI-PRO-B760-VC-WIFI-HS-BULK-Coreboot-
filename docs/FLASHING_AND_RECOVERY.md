# Flashing, 4-LED POST Diagnostics, & Recovery Guide (`MS-7D98` v2.0 DDR5)

## 1. Critical 1.8 V External SPI Flash Safety (First-Time T48 Flash Only)

- **Motherboard:** MSI PRO B760-VC WIFI HS BULK (`MS-7D98` PCB Rev 2.0, DDR5)
- **SPI Flash IC (`JSPI1` / onboard 8-pin):** `Macronix MX25U25635F` or `Winbond W25Q256JWFQ` (**`32 MiB`, `1.8 V` ONLY**)

### Mandatory Checklist Before Connecting XGecu T48 / Clip / `JSPI1`
1. **Unplug the ATX AC power cord** from the PSU and press the case power button for 3 seconds to discharge standby rails (`+5VSB` / `+3.3VSB` must be completely off).
2. Explicitly select **`MX25U25635F @ 1.8V`** or **`W25Q256JW @ 1.8V`** in `minipro` / XGecu software (**NEVER** select a `3.3 V` `JV`, `FV`, `BV`, or `25L25635F` part).
3. Read the entire 32 MiB chip **twice** (`chip_read_1.bin` and `chip_read_2.bin`) and verify both reads are 100% identical (`sha256sum`) before erasing or writing anything:
   ```bash
   ./tools/flash_t48.sh backup
   ```
4. Splice the built `coreboot.rom` (`SI_BIOS` `0x01000000..0x01ffffff`) onto your board's verified backup so your board's factory `SI_DESC` and `SI_ME` (`0x00000000..0x00ffffff`) remain byte-for-byte intact:
   ```bash
   python3 tools/assemble_image.py \
     --coreboot coreboot/build/coreboot.rom \
     --out ms7d98_spliced_coreboot_to_flash.rom \
     chip_read_1.bin chip_read_2.bin
   ```
5. Write & verify the spliced 32 MiB ROM, **disconnect the T48 completely**, then reconnect AC power.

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

---

## 3. Onboard 4-LED (`EZ Debug LED`) Hardware POST Milestones

| EZ Debug LED | Color | Firmware Stage | Expected Timing |
|---|---|---|---|
| **1. `CPU`** | Red | Pre-bootblock CPU reset & microcode FIT load | `< 0.1 s` |
| **2. `DRAM`** | Yellow | `romstage` + Intel FSP-M DDR5 training (`MrcFastBoot` cache on warm boots) | `~45–90 s` first cold boot; **`~1.4 s` warm boot** |
| **3. `VGA`** | White | Early `ramstage`: `HSPHY` load, `FSP-S` silicon init, PCIe & GPU BAR allocation | `~0.8 s` |
| **4. `BOOT`** | Green | Late `ramstage`: HDA, SMM, ACPI/SMBIOS/CFR tables, payload LZMA decompress, CSME EOP | `~0.9 s` |
| **ALL 4 OFF** | Off | Handed off to **64-bit EDK2 UEFI Payload** -> booting Linux | At **`~3.48 s`** (`cbmem -t`) |

---

## 4. Automatic 2-Boot Overclocking / Undervolting Watchdog Recovery

- Aggressive DDR5 timings (`Memory Try It!`, XMP, custom voltages/timings), aggressive `CPU Lite Load` undervolts, or `PCI_E1` Gen5 trials are tracked in upper CMOS (`0xF0..0xFF`, leaving standard RTC/CMOS `0x00..0xEF` untouched).
- If the system fails to complete POST twice in a row:
  - `PCI_E1` Gen5 automatically falls back to **PCIe Gen4** without blaming RAM.
  - Aggressive `CPU Lite Load` undervolts automatically bypass back to **Intel default AC/DC loadline**.
  - DDR5 automatically falls back to **Safe DDR5-3600 (Gear 2, 2N)** (and **DDR5-3200 Gear 4** after 4 failed boots) and displays a recovery banner on the `Memory` Setup page.
