# AI Agent Prompt — Flashing MSI `MS-7D98` (`PRO B760-VC WIFI HS BULK` v2.0, DDR5) with XGecu T48

Paste the prompt below into an AI coding agent (**Claude Code**, **Antigravity**, **Codex**, **Cursor**, **OpenCode**, etc.) on the machine connected to your **XGecu T48 (`TL866-3G`)** programmer.

---

## Copy-Paste Prompt for Your Next AI Agent

```text
Help me flash the built 32 MiB coreboot + EDK2 UEFI ROM onto my MSI PRO B760-VC WIFI HS BULK (MS-7D98 Rev 2.0, DDR5) motherboard using an XGecu T48 programmer.

Read `docs/FLASHING_AND_RECOVERY.md` and `tools/flash_t48.sh` first, and strictly follow these hardware safety invariants:

1. STRICTLY 1.8V SPI NOR ONLY (NEVER 3.3V):
   - Onboard SPI chip `U42` is 32 MiB (`33,554,432` bytes) and is populated by MSI with EITHER:
     * Winbond `W25Q256JWFQ` (`1.80V`, JEDEC ID `EF 60 19`, T48 profile `W25Q256JW@SOIC8`), OR
     * Macronix `MX25U25635F` (`1.80V`, JEDEC ID `C2 25 39`, T48 profile `MX25U25635F@SOIC8`).
   - NEVER select any 3.3V profile (`W25Q256JV`, `W25Q256FV`, `W25Q256BV`, `W25Q256DV`, `MX25L25635F`) — 3.3V permanently damages `U42` and the Intel B760 PCH.

2. POWER ISOLATION:
   - Confirm with me that the motherboard's ATX AC power cord is UNPLUGGED (and power button held 5s) before running any T48 read/write command.
   - Instruct me to disconnect the T48 completely from `JTPM1` / `U42` BEFORE reconnecting ATX AC power to boot-test.

3. JTPM1 6-WIRE PINOUT & ORIENTATION:
   - `U42` sits directly above the `JTPM1` (`2.0 mm` pitch) header with Chip Pin 1 (`CS#` dot) at the BOTTOM-RIGHT corner:
     * `JTPM1` Pin 5 -> `CS#`  (Chip Pin 1, T48 ZIF Adapter Pin 1)
     * `JTPM1` Pin 3 -> `MISO` (Chip Pin 2, T48 ZIF Adapter Pin 2)
     * `JTPM1` Pin 7 -> `GND`  (Chip Pin 4, T48 ZIF Adapter Pin 4)
     * `JTPM1` Pin 4 -> `MOSI` (Chip Pin 5, T48 ZIF Adapter Pin 5)
     * `JTPM1` Pin 6 -> `CLK`  (Chip Pin 6, T48 ZIF Adapter Pin 6)
     * `JTPM1` Pin 1 -> `1.8V VCC` (Chip Pin 8, T48 ZIF Adapter Pin 8)
     * (Chip Pins 3 `WP#` & 7 `HOLD#` have onboard pull-ups; leave open on 6-wire `JTPM1` and disable Pin Detect in Xgpro.)

4. EXACT EXECUTION WORKFLOW:
   - On Linux/macOS (`minipro` v0.7+):
     1) Run `./tools/flash_t48.sh --backup-only` (or `./flash_t48.sh --backup-only` inside the prebuilt T48 kit) to auto-detect 1.8V Winbond `EF 60 19` vs Macronix `C2 25 39`, read the 32 MiB chip twice, verify bit-for-bit SHA-256 identity + IFD `0x0FF0A55A`, and dry-run splice `SI_BIOS` (`0x01000000..0x01ffffff`) onto this board's exact `0x00000000..0x00ffffff` (`SI_DESC` + per-board `SI_ME`).
     2) Once `--backup-only` passes, run `./tools/flash_t48.sh --yes` (or `./tools/flash_t48.sh --coreboot coreboot/build/coreboot.rom --yes` from a source build, or `./flash_t48.sh --yes` inside the prebuilt T48 kit), which splices `SI_BIOS` onto this board's verified backup, writes, and performs an independent full 32 MiB post-write readback SHA-256 check.
   - On Windows (`Xgpro` GUI):
     1) Select `W25Q256JW @SOIC8` or `MX25U25635F @SOIC8` (`VDD = 1.80V`), uncheck `Pin Detect` for 6-wire `JTPM1`, keep `Check ID` ON.
     2) Read twice (`dump1.bin`, `dump2.bin`), splice with `python tools\assemble_image.py --coreboot coreboot\build\coreboot.rom --out ms7d98_spliced_to_flash.rom dump1.bin dump2.bin`, then Program + Verify `ms7d98_spliced_to_flash.rom`.
   - First boot & future updates:
     * Disconnect T48 first, reconnect AC, power on; first cold DDR5 training lights `DRAM_LED` for ~45–90s (1–2 `cf9` resets normal), then `VGA` -> `BOOT` -> `ALL 4 OFF` (~3.4s warm POST).
     * Once booted into Linux, `BLE=0` is unlocked — run `sudo ./tools/in_linux_postboot_check.sh` and use `sudo ./tools/ms7d98_mflash_and_erase.sh flash <new_32m.rom>` for all future 15-second internal updates without needing the T48 again.
```
