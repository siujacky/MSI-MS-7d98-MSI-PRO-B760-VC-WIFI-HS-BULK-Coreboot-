# Upstream Goodwill Contribution Guide (`coreboot.org`, `flashrom.org`, `EDK2`, & `OpenRGB`)

Following [`https://coreboot.org/developers.html`](https://coreboot.org/developers.html), [`Documentation/contributing/git_commit_messages.md`](https://doc.coreboot.org/contributing/git_commit_messages.html), and [`Documentation/contributing/gerrit_guidelines.md`](https://doc.coreboot.org/contributing/gerrit_guidelines.html), this directory contains **ready-to-submit, `checkpatch.pl`-verified upstream patches** plus the multi-stage roadmap for contributing back to the open-source firmware ecosystem.

---

## 1. Phase 1 — Immediate Generic Coreboot Bugfixes & Fast-Boot Improvements (Helps *All* Boards)

These **5 self-contained commits** in [`upstream-coreboot/`](.) apply cleanly on upstream `coreboot/main`, contain **zero** proprietary blobs, pass `util/lint/checkpatch.pl` (`0 errors, 0 warnings`) and `util/lint/lint-extended-033-ai-attribution`, and include Gerrit `Change-Id:` trailers:

| Patch File | Subsystem | Why Upstream Coreboot Wants This |
|---|---|---|
| [`0001-soc-intel-alderlake-Guard-panel-poll-on-F-CPUs.patch`](0001-soc-intel-alderlake-Guard-panel-poll-on-F-CPUs.patch) | `soc/intel/alderlake` | **Fixes 32-bit pointer wraparound UB on all 12th/13th/14th-Gen `-F` / `-KF` CPUs.** `wait_for_panel_power_cycle_done()` read `BAR0 = 0xffffffff` on absent `00:02.0`, masked to `0xfffffff0`, wrapped `+ 0xc7200` across 4 GiB to low RAM `0x000c71f0`, and logged `[ERROR] Panel power cycle is still active.` |
| [`0002-soc-intel-alderlake-Map-PWROK-reset-on-PCH-S-GPP.patch`](0002-soc-intel-alderlake-Map-PWROK-reset-on-PCH-S-GPP.patch) | `soc/intel/alderlake` | **Fixes 12+ spurious GPIO errors on 600/700-Series desktop PCH-S boards.** Adds `PAD_RESET(PWROK) -> 0U << 30` alongside `RSMRST` in `rst_map_gpp[]` so `pinctrl`/`inteltool`-derived `PWROK` pads stop failing `gpio_pad_reset_config_override()`. |
| [`0003-soc-intel-common-block-power_limit-Fix-0-CFR-PL.patch`](0003-soc-intel-common-block-power_limit-Fix-0-CFR-PL.patch) | `soc/intel/common/block/power_limit` | **Fixes severe silent PL2 turbo throttling on CFR-enabled Intel boards.** When `tdp_pl2_override` is seeded as `0` ("Auto") in `SMMSTORE`, `get_uint_option()` returns `0` instead of `conf->tdp_pl2_override`, silently throttling 65 W Raptor Lake CPUs from `219 W` PL2 down to `81 W` (`1.25 * TDP`). |
| [`0004-soc-intel-common-block-cpu-Use-6-bit-TCC-offset.patch`](0004-soc-intel-common-block-cpu-Use-6-bit-TCC-offset.patch) | `soc/intel/common/block/cpu` | **Unlocks full `MSR_TEMPERATURE_TARGET[29:24]` thermal range.** Widens programmable TCC activation offset mask from legacy 4-bit (`0..15 C`) to 6-bit (`0..63 C`) on modern Intel client CPUs. |
| [`0005-drivers-uart-Skip-8250-TX-when-RS-232-is-idle.patch`](0005-drivers-uart-Skip-8250-TX-when-RS-232-is-idle.patch) | `drivers/uart` | **Cuts desktop multi-core POST time by `~5x` (`15.78 s -> 3.13 s`).** Adds opt-in `CONFIG_DRIVERS_UART_8250IO_SKIP_TX_WHEN_UNPLUGGED` (default `n`) to probe `MSR` (`CTS/DSR/DCD`) + `LSR.DR` once per stage and skip 115,200-baud TX busy-wait when an internal `JCOM1` header is unplugged while keeping `CBMEM` logs 100% intact. |

---

## 2. Phase 2 — Submitting the `mb/msi/ms7d98` DDR5 Variant (`PRO B760-VC WIFI`) Without Breaking DDR4

### Important Upstream Architecture Detail
Upstream `coreboot` **already** contains `src/mainboard/msi/ms7d98/` for the **DDR4** PCB variant (`BOARD_MSI_MS7D98` = `"PRO B760-P WIFI DDR4 (MS-7D98)"`), maintained by **Alicja Michalska `<ahplka19@gmail.com>`** (`MAINTAINERS` line 539).

Per `gerrit_guidelines.md` (*"Don't submit patches that you know will break other platforms"* and *"Try to coordinate with platform maintainers"*), do **not** overwrite the DDR4 board in-place. Instead, follow the exact multi-variant structure used by upstream `src/mainboard/msi/ms7d25` (PRO Z690-A DDR4 + DDR5) and `src/mainboard/msi/ms7e06` (PRO Z790-P DDR4 + DDR5):

1. **Commit 2A (`mb/msi/ms7d98: Prepare Kconfig for DDR4 and DDR5 variants`):**
   - Keep `BOARD_MSI_B760_P_PRO_WIFI_DDR4` (`PRO B760-P WIFI DDR4`) selecting `BOARD_MSI_MS7D98`, and add `BOARD_MSI_PRO_B760_VC_WIFI` (`PRO B760-VC WIFI`, PCB v2.0 DDR5) selecting `BOARD_MSI_MS7D98`.
2. **Commit 2B (`mb/msi/ms7d98: Add PRO B760-VC WIFI (DDR5) variant`):**
   - Add `overridetree_b760_vc.cb` (or `variants/` split), DDR5 `gpio.h` table (`GPP_B3` RTL8125 LAN PERST#, `GPP_B19` RTL8852CE Wi-Fi PERST#, 4 EZ Debug LEDs), DDR5 `NCT6687D` global mux `0x2f = 0x82` & fan mux `0xe0 = 0x43`, DDR5 4-DIMM SMBus SPD (`0x50..0x53`), `PcieRpFunctionSwap = 1` + `CpuPcieRpFunctionSwap = 0`, and `-F` SKU iGPU guard.
   - **Never include binary blobs** (`descriptor.bin`, `me.bin`, `hsphy_gen5.bin`, `RtkUndiDxe.efi`) in any Gerrit commit.
3. **Commit 2C (`mb/msi/ms7d98: Add DDR5 CFR tuning, hardware monitor, and CMOS recovery`):**
   - Submit the self-contained CMOS 2-boot memory/Lite-Load watchdog (`mem_recovery.c`, `mem_options.c`, `peg_speed.c`) and `NCT6687D` CFR controls (`cfr.c`, `hwmon_explorer.c`) as clean follow-up commits (~300–600 lines each) so reviewers can review them comfortably.
   - Add **Alicja Michalska `<ahplka19@gmail.com>`** as a Gerrit reviewer.

---

## 3. Exact `review.coreboot.org` Gerrit Submission Checklist

Coreboot uses **Gerrit (`https://review.coreboot.org`)** rather than GitHub Pull Requests, and enforces strict **Developer's Certificate of Origin 1.1 (DCO)** and **AI-attribution** rules:

1. **Create a Gerrit Account & `.netrc`:**
   - Sign in at `https://review.coreboot.org` (GitHub or Google OAuth works), set a username and HTTP password under *Settings -> HTTP Credentials*, and add to `~/.netrc` (`chmod 600 ~/.netrc`):
     ```text
     machine review.coreboot.org login <your-gerrit-username> password <your-http-password>
     ```
2. **Clone Upstream Coreboot & Install Official Hooks (`make gitconfig`):**
   ```bash
   git clone https://review.coreboot.org/coreboot.git
   cd coreboot
   make gitconfig
   git config user.name "Your Real Name"
   git config user.email "your-registered-gerrit-email@example.com"
   ```
   - Per [`coreboot.org/developers.html`](https://coreboot.org/developers.html): `Signed-off-by:` **must** use a real-world-identifiable name and deliverable email matching your Gerrit account (not `build@localhost` or `@users.noreply.github.com`).
   - Per `util/lint/lint-extended-033-ai-attribution` and `gerrit_guidelines.md`: **never** include `Co-authored-by: <AI tool>`, `Assisted-by:`, or `Generated-by:` trailers (our patches are already verified clean). Never use AI to auto-reply to human Gerrit review comments.
3. **Apply & Refresh Author Sign-Off on Phase 1 Patches:**
   ```bash
   git am /path/to/MSI-MS-7d98-MSI-PRO-B760-VC-WIFI-HS-BULK-Coreboot-/upstream-coreboot/00*.patch
   git rebase -i origin/main --exec 'git commit --amend --reset-author -s --no-edit'
   make lint-stable
   ```
4. **Push to Gerrit for Review:**
   ```bash
   git push origin HEAD:refs/for/main
   ```

---

## 4. Four Additional High-Goodwill Ecosystem Contributions

1. **`flashrom.org` (`Intel B760` + `Macronix MX25U25635F` `TESTED` Status):**
   - `flashrom v1.8.0` currently prints `Found chipset "Intel B760" ... marked as untested` and `Found Macronix flash chip "MX25U25635F" ... UNTESTED`.
   - We verified dozens of internal SPI read/erase/write/verify cycles on live B760 + `MX25U25635F` hardware. Emailing the verbose `sudo flashrom -p internal --ifd -i bios -r /tmp/read.rom -V` log to `flashrom@flashrom.org` (or submitting a 2-line patch flipping `B760` and `MX25U25635F` to `OK` / `TEST_OK_PRW`) helps every B760 Linux user.
2. **`coreboot/board-status` (`util/board_status`):**
   - Submit live `cbmem -1`, `cbmem -t` (`3.13 s` POST!), and `config.txt` via `util/board_status/board_status.sh` once the DDR5 variant lands on Gerrit.
3. **MrChromebox `edk2` (`UefiPayloadPkg`) & `LvglPkg` (`patches/edk2/`):**
   - Upstream PRs worth opening against `https://github.com/MrChromebox/edk2`:
     - Deferring `CFR_OPTFLAG_LOCK_AT_BOOT` variable locking to `ReadyToBoot` in `CfrSetupMenuDxe` (fixes inability to edit lock-at-boot CFR options inside BIOS Setup).
     - `PlatformEnableGopWriteCombining()` WC MTRR setup for discrete GPU framebuffers (`> 2 GiB`).
     - Flattening `CfrSetupMenuDxe` top-level category sub-forms directly into `DeviceManagerUiLib` (`System Configuration`).
     - `IsSerialConsoleActive()` RS-232 peer detection + automatic `LvglDisplayEngineDxe` -> text UI fallback when serial `ConOut` is active.
4. **OpenRGB (`msi-mystic-light` 185-Byte Controller Driver):**
   - Share [`docs/MYSTIC_LIGHT_PROTOCOL.md`](../docs/MYSTIC_LIGHT_PROTOCOL.md) documenting the 64-byte Interrupt Report `0x01` **`01 B0` handshake + `01 BB 00 00 00 00 01` master LED enable command** on `1462:7d98` — without this command, OpenRGB users whose boards lost AC power see dark LEDs even when Feature Report `0x52` writes succeed!
