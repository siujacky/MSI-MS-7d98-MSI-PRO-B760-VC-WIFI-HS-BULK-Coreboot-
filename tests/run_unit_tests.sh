#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Layer 4 Verifier: Host C Unit Test Suite for mem_options.c, mem_recovery.c, and peg_speed.c
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [ -d "$ROOT/src/mainboard/msi/ms7d98" ]; then
	MB="$ROOT/src/mainboard/msi/ms7d98"
else
	MB="$ROOT/coreboot/src/mainboard/msi/ms7d98"
fi
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

mkdir -p "$TMP/inc/console" "$TMP/inc/fsp" "$TMP/inc/intelblocks" "$TMP/inc/pc80" "$TMP/inc/soc"

cat >"$TMP/inc/types.h" <<'EOF'
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#define __packed __attribute__((packed))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define ENV_RAMINIT 1
#define ENV_RAMSTAGE 0
#define BIT(x) (1u<<(x))
EOF

cat >"$TMP/inc/cf9_reset.h" <<'EOF'
#pragma once
void cf9_reset_prepare(void);
EOF

cat >"$TMP/inc/option.h" <<'EOF'
#pragma once
unsigned int get_uint_option(const char *n, unsigned int f);
EOF

cat >"$TMP/inc/console/console.h" <<'EOF'
#pragma once
#include <stdio.h>
#define BIOS_INFO 0
#define BIOS_WARNING 0
extern char last[512];
#define printk(l, ...) snprintf(last, sizeof(last), __VA_ARGS__)
EOF

cat >"$TMP/inc/fsp/api.h" <<'EOF'
#pragma once
#include <types.h>
#define FSP_BOOT_WITH_FULL_CONFIGURATION 0
#define FSP_BOOT_ASSUMING_NO_CONFIGURATION_CHANGES 2
#define FSP_BOOT_ON_S3_RESUME 0x11
typedef struct { uint32_t NvsBufferPtr, BootMode; } FSPM_ARCH_UPD;
typedef struct {
	uint32_t MemorySpdPtr000, MemorySpdPtr001, MemorySpdPtr100, MemorySpdPtr101;
	uint16_t MemorySpdDataLen;
	uint16_t DdrFreqLimit, VddVoltage, VddqVoltage, VppVoltage, tRAS, tRFC, tREFI, tFAW;
	uint16_t tRFCpb, tRFC2, tRFC4;
	uint8_t SpdProfileSelected, OCSafeMode, DdrSpeedControl, MrcSafeConfig, SafeMode;
	uint8_t SaGv, GearRatio, NModeSupport, PowerDownMode, MrcFastBoot, RMT, TrainTrace;
	uint8_t tCL, tRCDtRP, tCWL, tWR, tRRD, tRTP, tWTR;
	uint8_t tRRD_L, tRRD_S, tWTR_L, tWTR_S;
} FSP_M_CONFIG;
typedef struct { FSPM_ARCH_UPD FspmArchUpd; FSP_M_CONFIG FspmConfig; } FSPM_UPD;
EOF

cat >"$TMP/inc/intelblocks/pmclib.h" <<'EOF'
#pragma once
#include <types.h>
struct chipset_power_state { uint32_t gen_pmcon_b; };
struct chipset_power_state *pmc_get_power_state(void);
EOF

cat >"$TMP/inc/pc80/mc146818rtc.h" <<'EOF'
#pragma once
extern unsigned char cmos[256];
extern int cmos_writes;
static inline unsigned char cmos_read(unsigned char a) { return cmos[a]; }
static inline void cmos_write(unsigned char v, unsigned char a) { cmos[a] = v; cmos_writes++; }
EOF

cat >"$TMP/inc/soc/pm.h" <<'EOF'
#pragma once
#define RTC_BATTERY_DEAD 4
EOF

cat >"$TMP/inc/soc/romstage.h" <<'EOF'
#pragma once
#include <fsp/api.h>
EOF

cat >"$TMP/test_mem.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <soc/pm.h>
#include "mem_options.h"
#include "mem_recovery.h"

void cf9_reset_prepare(void);
unsigned char cmos[256];
int cmos_writes;
char last[512];

static struct { const char *n; unsigned v; } o[64];
static int no;
static struct chipset_power_state { uint32_t gen_pmcon_b; } ps;
struct chipset_power_state *pmc_get_power_state(void) { return &ps; }
static uint8_t *spd;
static int fails;

unsigned int get_uint_option(const char *n, unsigned f)
{
	for (int i = 0; i < no; i++)
		if (!strcmp(o[i].n, n))
			return o[i].v;
	return f;
}

static void set(const char *n, unsigned v)
{
	for (int i = 0; i < no; i++) {
		if (!strcmp(o[i].n, n)) {
			o[i].v = v;
			return;
		}
	}
	o[no].n = n;
	o[no++].v = v;
}

static enum mem_level last_boot_lvl;

static FSPM_UPD boot(int s3)
{
	FSPM_UPD u;
	memset(&u, 0, sizeof(u));
	u.FspmConfig.SaGv = 5;
	u.FspmConfig.PowerDownMode = 0xff;
	u.FspmConfig.MrcFastBoot = 1;
	u.FspmConfig.MemorySpdPtr001 = (uint32_t)(uintptr_t)spd;
	u.FspmConfig.MemorySpdPtr101 = (uint32_t)(uintptr_t)(spd + 1024);
	u.FspmConfig.MemorySpdDataLen = 1024;
	u.FspmArchUpd.NvsBufferPtr = 0x1234;
	u.FspmArchUpd.BootMode = s3 ? 0x11 : 2;
	last_boot_lvl = mem_options_apply(&u);
	return u;
}

#define C(c, m) do { \
	int k = (c); \
	printf("%s  %s\n", k ? "PASS" : "FAIL", m); \
	if (!k) { fails++; printf("   last: %s\n", last); } \
} while (0)
#define F(u) (u).FspmConfig

int main(void)
{
	spd = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
	for (int i = 0; i < 2048; i++)
		spd[i] = (uint8_t)(i * 7);
	for (int i = 0; i < 256; i++)
		cmos[i] = (unsigned char)rand();
	unsigned char orig[256];
	memcpy(orig, cmos, 256);

	FSPM_UPD u = boot(0);
	C(!F(u).SpdProfileSelected && !F(u).DdrFreqLimit && !F(u).DdrSpeedControl &&
	  F(u).SaGv == 5 && F(u).PowerDownMode == 0xff && !F(u).VddVoltage &&
	  !F(u).VddqVoltage && !F(u).NModeSupport && !F(u).SafeMode && !F(u).RMT && !F(u).TrainTrace,
	  "garbage CMOS + defaults: every memory UPD left at Intel default");
	C(!u.FspmArchUpd.NvsBufferPtr && !F(u).MrcFastBoot, "first boot trains fully");

	for (int i = 0; i < 4; i++) { cf9_reset_prepare(); u = boot(0); }
	C(!F(u).DdrFreqLimit, "4 planned FSP resets during training are not counted as failures");
	mem_recovery_success();

	u = boot(0);
	C(u.FspmArchUpd.NvsBufferPtr && F(u).MrcFastBoot, "second boot reuses MRC cache");
	mem_recovery_success();

	for (int i = 0; i < 30; i++) { cf9_reset_prepare(); u = boot(0); mem_recovery_success(); }
	C(!F(u).DdrFreqLimit, "30 normal reboots never trigger recovery");

	/* Test RMT & TrainTrace toggles and ensure RMT is suppressed in recovery */
	set("mem_rmt", 1);
	set("mem_train_trace", 1);
	set("mem_profile", 2);
	u = boot(0);
	C(F(u).SpdProfileSelected == 2 && F(u).OCSafeMode == 1 && F(u).RMT == 1 && F(u).TrainTrace == 1 &&
	  !u.FspmArchUpd.NvsBufferPtr, "XMP1 + RMT + TrainTrace applied and retrained");
	u = boot(0);
	C(F(u).SpdProfileSelected == 2, "1 hang: still tries XMP1");
	u = boot(0);
	C(F(u).SpdProfileSelected == 0 && F(u).DdrFreqLimit == 3600 && !F(u).SaGv &&
	  !F(u).VddVoltage && F(u).RMT == 0 && F(u).TrainTrace == 1 && mem_recovery_level() == 1,
	  "2 hangs: enters Safe 3600 recovery, forces RMT off while keeping TrainTrace on");
	mem_recovery_success();

	for (int i = 0; i < 5; i++) { u = boot(0); mem_recovery_success(); }
	C(F(u).DdrFreqLimit == 3600 && u.FspmArchUpd.NvsBufferPtr, "recovery persists across boots with fast boot");

	int w = cmos_writes;
	u = boot(1);
	C(F(u).DdrFreqLimit == 3600 && u.FspmArchUpd.NvsBufferPtr && w == cmos_writes &&
	  u.FspmArchUpd.BootMode == 0x11, "S3 sleep resume preserves state with 0 CMOS writes");

	set("mem_rmt", 0);
	set("mem_retry", 1);
	u = boot(0);
	C(F(u).SpdProfileSelected == 2, "retry toggle tries XMP1 again");
	u = boot(0); u = boot(0); u = boot(0); u = boot(0);
	C(F(u).DdrFreqLimit == 3200 && F(u).GearRatio == 2 && !F(u).SaGv, "4 hangs: escalates to Last Resort 3200 Gear 2");
	for (int i = 0; i < 300; i++) u = boot(0);
	C(F(u).DdrFreqLimit == 3200, "300 more hangs saturate cleanly without wraparound");
	mem_recovery_success();

	/* Byte 520 is in the upper half of 1024-byte DDR5 SPD5118! */
	spd[520] ^= 1;
	u = boot(0);
	C(F(u).SpdProfileSelected == 2, "DDR5 upper-512B SPD change detected -> fresh user trial");
	mem_recovery_success();

	set("mem_max_freq", 5200);
	int n = 0;
	do { u = boot(0); cf9_reset_prepare(); n++; } while ((!F(u).DdrFreqLimit || F(u).DdrFreqLimit == 5200) && n < 100);
	C(F(u).DdrFreqLimit == 3600 && n < 100, "endless FSP reset loop bounded and enters recovery");
	mem_recovery_success();

	set("mem_profile", 0);
	set("mem_max_freq", 9999);
	set("mem_vdd_mv", 3000);
	set("mem_gear", 3);
	u = boot(0);
	C(!F(u).DdrFreqLimit && !F(u).VddVoltage && !F(u).GearRatio, "out-of-range stored values safely ignored");
	mem_recovery_success();

	set("mem_profile", 1);
	set("mem_tcl", 40);
	set("mem_vdd_mv", 1250);
	u = boot(0);
	C(F(u).tCL == 40 && F(u).VddVoltage == 1250 && F(u).VddqVoltage == 1250, "custom timings & VDD/VDDQ applied");
	mem_recovery_success();

	memset(cmos, 0, 256);
	memcpy(orig, cmos, 256);
	u = boot(0);
	C(F(u).DdrFreqLimit == 3600 && !F(u).VddVoltage, "CMOS cleared while custom profile stored -> safe 3600");
	mem_recovery_success();

	set("mem_tcl", 42);
	u = boot(0);
	C(F(u).tCL == 42, "changing setting exits CMOS-loss safe mode");
	mem_recovery_success();

	ps.gen_pmcon_b = RTC_BATTERY_DEAD;
	u = boot(0);
	C(F(u).DdrFreqLimit == 3600, "RTC_BATTERY_DEAD triggers safe 3600");
	mem_recovery_success();
	ps.gen_pmcon_b = 0;

	/* Test "Memory Try It!" DDR5-6000 CL36 1.35V preset + extended sub-timings + CPU OC watchdog */
	set("mem_try_it", 7);
	set("mem_vdd_mv", 0);
	set("mem_max_freq", 0);
	u = boot(0);
	C(F(u).SpdProfileSelected == 1 && F(u).DdrFreqLimit == 6000 && F(u).tCL == 36 &&
	  F(u).tRCDtRP == 38 && F(u).tRAS == 76 && F(u).tCWL == 34 &&
	  F(u).VddVoltage == 1350 && F(u).VddqVoltage == 1350 && F(u).NModeSupport == 2,
	  "Memory Try It! preset 7 applies DDR5-6000 CL36-38-38-76 @ 1.35V 2N");
	u = boot(0); u = boot(0);
	C(F(u).DdrFreqLimit == 3600 && mem_recovery_level() == 1,
	  "Memory Try It! falls back to safe DDR5-3600 after 2 failed boots");
	mem_recovery_success();

	set("mem_try_it", 0);
	set("mem_profile", 1);
	set("mem_vdd_mv", 1435);
	set("mem_trfcpb", 480);
	set("mem_trfc2", 520);
	set("mem_trfc4", 360);
	set("mem_trrd_l", 12);
	set("mem_trrd_s", 8);
	set("mem_twtr_l", 24);
	set("mem_twtr_s", 6);
	u = boot(0);
	C(F(u).VddVoltage == 1435 && F(u).tRFCpb == 480 && F(u).tRFC2 == 520 &&
	  F(u).tRFC4 == 360 && F(u).tRRD_L == 12 && F(u).tRRD_S == 8 &&
	  F(u).tWTR_L == 24 && F(u).tWTR_S == 6,
	  "Extended Raptor Lake DDR5 sub-timings & 1.435V VDD/VDDQ applied");
	mem_recovery_success();

	/* Reset memory to pure JEDEC defaults and verify CPU Lite Load watchdog recovery */
	no = 0;
	u = boot(0);
	mem_recovery_success();
	/* Seeding SMMSTORE CFR defaults (cpu_ac_loadline=110, cpu_dc_loadline=110 with Auto Lite Load) must NOT force DDR5 retrain */
	set("cpu_ac_loadline", 110);
	set("cpu_dc_loadline", 110);
	u = boot(0);
	C(u.FspmArchUpd.NvsBufferPtr != 0 && F(u).MrcFastBoot == 1,
	  "Seeded CFR defaults (cpu_ac/dc_loadline=110 while Lite Load=Auto) preserve MrcFastBoot without retrain");
	mem_recovery_success();
	set("cpu_lite_load", 1);
	u = boot(0); /* hang 1 with aggressive Mode 1 undervolt */
	C(mem_recovery_level() == 0, "CPU Lite Load Mode 1: 1st trial armed in CMOS watchdog");
	u = boot(0); /* hang 2 */
	u = boot(0);
	C(mem_recovery_level() == 1, "CPU Lite Load Mode 1: 2 failed boots enter CMOS recovery (bypasses UV)");
	mem_recovery_success();
	set("cpu_lite_load", 9);
	u = boot(0);
	C(mem_recovery_level() == 0 && last_boot_lvl == MEM_LEVEL_USER,
	  "Changing CPU Lite Load to Mode 9 exits recovery automatically");
	mem_recovery_success();

	/* Verify P-Core / E-Core / Ring / AVX2 ratio overrides are guarded by the 2-boot CMOS watchdog */
	no = 0;
	u = boot(0);
	mem_recovery_success();
	set("pcore_max_ratio", 56);
	set("max_ring_ratio", 48);
	set("avx2_ratio_offset", 2);
	u = boot(0); /* hang 1 */
	C(last_boot_lvl == MEM_LEVEL_USER, "P-Core/Ring/AVX2 ratio override: 1st trial returns MEM_LEVEL_USER");
	u = boot(0); /* hang 2 */
	u = boot(0);
	C(last_boot_lvl == MEM_LEVEL_SAFE && mem_recovery_level() == MEM_LEVEL_SAFE,
	  "P-Core/Ring/AVX2 ratio override: 2 hangs return MEM_LEVEL_SAFE recovery");
	mem_recovery_success();
	set("pcore_max_ratio", 50);
	u = boot(0);
	C(last_boot_lvl == MEM_LEVEL_USER, "Adjusting pcore_max_ratio to 50x exits recovery cleanly");
	mem_recovery_success();

	/* Verify mem_recovery=0 still invalidates MrcFastBoot when memory settings change */
	no = 0;
	set("mem_recovery", 0);
	u = boot(0);
	C(!u.FspmArchUpd.NvsBufferPtr && !F(u).MrcFastBoot,
	  "mem_recovery=0: initial boot after disabling recovery performs full training");
	u = boot(0);
	C(u.FspmArchUpd.NvsBufferPtr != 0 && F(u).MrcFastBoot == 1,
	  "mem_recovery=0: unchanged config reuses MrcFastBoot cache");
	set("mem_profile", 2);
	u = boot(0);
	C(!u.FspmArchUpd.NvsBufferPtr && !F(u).MrcFastBoot && F(u).SpdProfileSelected == 2,
	  "mem_recovery=0: changing mem_profile to XMP1 forces full MRC retraining");
	set("mem_recovery", 1);
	u = boot(0);
	C(u.FspmArchUpd.NvsBufferPtr != 0 && F(u).MrcFastBoot == 1 && last_boot_lvl == MEM_LEVEL_USER,
	  "Re-enabling mem_recovery=1 preserves trained hash without false CMOS-loss fallback");
	mem_recovery_success();

	int untouched = 1;
	for (int i = 0; i < 0xf0; i++)
		untouched &= (orig[i] == cmos[i]);
	for (int i = 0xfc; i < 0x100; i++)
		untouched &= (orig[i] == cmos[i]);
	C(untouched, "mem_state strictly confined to CMOS 0xF0..0xFB (0x00..0xEF & 0xFC..0xFF untouched)");

	return fails;
}
EOF

cat >"$TMP/test_peg.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mem_recovery.h"
#include "peg_speed.h"

void cf9_reset_prepare(void);
unsigned char cmos[256];
int cmos_writes;
char last[512];
static int fails, opt;

static int boot(int s3)
{
	bool failed;
	int g = peg_gen5_begin(opt != 0, s3 != 0, &failed);
	if (failed)
		mem_recovery_forgive();
	if (!s3)
		mem_recovery_begin(0x1234, false, false);
	return g;
}

static void ok(void)
{
	mem_recovery_success();
	peg_gen5_success();
}

#define C(c, m) do { int k = (c); printf("%s  %s\n", k ? "PASS" : "FAIL", m); if (!k) fails++; } while (0)

int main(void)
{
	for (int i = 0; i < 256; i++)
		cmos[i] = (unsigned char)rand();
	unsigned char orig[256];
	memcpy(orig, cmos, 256);

	int g = boot(0);
	C(!g, "garbage CMOS, option off: Gen4");
	ok();
	for (int i = 0; i < 5; i++) { g = boot(0); ok(); }
	C(!g && peg_gen5_status() == 0, "option off stays Gen4, status normal");

	opt = 1;
	g = boot(0);
	C(g && peg_gen5_pending(), "option on: Gen5 attempted");
	ok();
	C(!peg_gen5_pending(), "good boot clears pending flag");

	for (int i = 0; i < 30; i++) { g = boot(0); cf9_reset_prepare(); g &= boot(0); ok(); }
	C(g && peg_gen5_status() == 0, "30 boots with planned firmware resets: Gen5 kept");

	int w = cmos_writes;
	g = boot(1);
	C(g && w == cmos_writes, "S3 sleep resume: Gen5 kept, 0 CMOS writes");

	g = boot(0); /* hang 1 */
	g = boot(0);
	C(g && mem_recovery_level() == 0, "1 hang: Gen5 retried once, memory not blamed");
	g = boot(0); /* hang 2 */
	C(!g && peg_gen5_status() == PEG_STATUS_FALLBACK_BOOT && mem_recovery_level() == 0,
	  "2 hangs: falls back to Gen4, memory still not blamed");
	ok();

	for (int i = 0; i < 10; i++) { g = boot(0); ok(); }
	C(!g, "Gen4 fallback persists across good boots");
	g = boot(1);
	C(!g, "S3 resume after fallback stays Gen4");

	g = boot(0); g = boot(0); g = boot(0);
	C(!g && mem_recovery_level() == 1, "hangs continuing at Gen4 escalate to memory recovery");
	ok();

	opt = 0; g = boot(0); ok();
	opt = 1; g = boot(0);
	C(g && peg_gen5_status() == 0, "toggling option off then on re-arms Gen5 trial");

	peg_gen5_link_failed();
	C(!peg_gen5_pending() && peg_gen5_status() == PEG_STATUS_FALLBACK_LINK,
	  "degraded/down link records FALLBACK_LINK");
	cf9_reset_prepare();
	g = boot(0);
	C(!g && mem_recovery_level() == 1, "planned reset after link failure uses Gen4 without blaming RAM");
	ok();

	opt = 0; boot(0); ok();
	opt = 1;
	int n = 0;
	do { g = boot(0); cf9_reset_prepare(); n++; } while (g && n < 100);
	C(!g && n < 100, "endless reset loop with Gen5 falls back to Gen4");
	ok();

	memset(cmos + 0xfc, 0, 4);
	g = boot(0);
	C(g, "CMOS clear re-arms Gen5 trial");
	ok();

	cmos[0xfd] ^= 0x40;
	g = boot(0);
	C(g && peg_gen5_status() == 0, "corrupted CMOS state discarded safely");
	ok();

	int same = 1;
	for (int i = 0; i < 0xf0; i++)
		same &= (orig[i] == cmos[i]);
	C(same, "mem_state (0xF0..0xFB) + peg_state (0xFC..0xFF) leave CMOS 0x00..0xEF (incl. PTT 0xEC..0xEF) untouched");

	return fails;
}
EOF

cat >"$TMP/test_oem.c" <<'EOF'
#include <stdio.h>
#include <string.h>
#include "oem_features.h"

static int fails;
#define C(c, m) do { int k = (c); printf("%s  %s\n", k ? "PASS" : "FAIL", m); if (!k) fails++; } while (0)

int main(void)
{
	/* 1. AC Power Loss 4-register state machine */
	struct ms7d98_ac_loss_regs ac;

	ac = ms7d98_calc_ac_loss_regs(MS7D98_AC_LOSS_ON, false, 0x05, 0x0d, 0x01, 0x74);
	C(ac.ldn_a_eb == 0x25 && ac.ldn_a_e7 == 0x1d && ac.ldn_a_ec == 0x01 && ac.ldn_d_f0 == 0x35,
	  "AC Power Loss = Power On matches live DDR5 superiotool (0xeb=0x20|low, 0xe7=0x1d, 0xf0=0x31|mid)");

	ac = ms7d98_calc_ac_loss_regs(MS7D98_AC_LOSS_OFF, false, 0x65, 0x1d, 0x00, 0x31);
	C(ac.ldn_a_eb == 0x05 && ac.ldn_a_e7 == 0x0d && ac.ldn_a_ec == 0x01 && ac.ldn_d_f0 == 0x30,
	  "AC Power Loss = Power Off clears 0xeb[6:5], clears 0xe7[4], sets 0xec[0]=1, clears 0xf0[0]");

	ac = ms7d98_calc_ac_loss_regs(MS7D98_AC_LOSS_LAST_STATE, false, 0x00, 0x0d, 0x01, 0x31);
	C(ac.ldn_a_eb == 0x60 && ac.ldn_a_e7 == 0x1d && ac.ldn_a_ec == 0x00 && ac.ldn_d_f0 == 0x30,
	  "AC Power Loss = Last State (S0 active): latches ON (0xeb=0x60, 0xe7[4]=1, 0xec[0]=0)");

	ac = ms7d98_calc_ac_loss_regs(MS7D98_AC_LOSS_LAST_STATE, true, ac.ldn_a_eb, ac.ldn_a_e7, ac.ldn_a_ec, ac.ldn_d_f0);
	C(ac.ldn_a_eb == 0x60 && ac.ldn_a_e7 == 0x0d && ac.ldn_a_ec == 0x01 && ac.ldn_d_f0 == 0x30,
	  "AC Power Loss = Last State (S4/S5 shutdown): latches OFF (0xeb=0x60, 0xe7[4]=0, 0xec[0]=1)");

	ac = ms7d98_calc_ac_loss_regs(99, false, 0x60, 0x1d, 0x00, 0x31);
	C(ac.ldn_a_eb == 0x00 && ac.ldn_a_e7 == 0x0d && ac.ldn_d_f0 == 0x30,
	  "AC Power Loss: out-of-range option safely defaults to Power Off");

	/* 2. ErP Ready & 5V_DUAL USB / LAN Standby Power Rails */
	struct ms7d98_standby_regs st;

	st = ms7d98_calc_standby_regs(false, true, false, false, false, 0x00, 0x03);
	C(st.ldn_d_30 == 0x20 && st.ec_p0_3d == 0x43,
	  "Standby rails (S0 default): LDN 0x0d 0x30=0x20, EC 0x3d=0x40|low (USB powered, WoL off)");

	st = ms7d98_calc_standby_regs(true, false, false, true, false, 0x20, 0x00);
	C(st.ldn_d_30 == 0xa1 && st.ec_p0_3d == 0x40,
	  "Standby rails (S0/S3 with ErP=1 & USB_Stby=0): keeps 5V_DUAL USB alive in S0/S3!");

	st = ms7d98_calc_standby_regs(true, true, true, true, true, 0x20, 0xc3);
	C(st.ldn_d_30 == 0xa1 && st.ec_p0_3d == 0x03,
	  "Standby rails (S4/S5 with ErP=1): enables deep sleep 0xa1 and cuts both USB & LAN standby rails");

	st = ms7d98_calc_standby_regs(false, false, false, false, true, 0x20, 0xc0);
	C(st.ldn_d_30 == 0x20 && st.ec_p0_3d == 0x00,
	  "Standby rails (S4/S5 with USB_Stby=0 & Wake_USB=0): turns off USB VBUS while shut down");

	st = ms7d98_calc_standby_regs(false, false, true, true, true, 0x20, 0x00);
	C(st.ldn_d_30 == 0x20 && st.ec_p0_3d == 0xc0,
	  "Standby rails (S4/S5 with Wake_USB=1 & Wake_LAN=1): keeps USB & LAN wake rails active");

	/* 3. Front-Panel JFP1 Power LED (S0 vs S3) */
	struct ms7d98_power_led_regs led0 = ms7d98_calc_power_led_regs(0, false);
	struct ms7d98_power_led_regs leds3 = ms7d98_calc_power_led_regs(0, true);
	struct ms7d98_power_led_regs ledb = ms7d98_calc_power_led_regs(1, true);
	struct ms7d98_power_led_regs ledoff = ms7d98_calc_power_led_regs(2, false);
	C(led0.ldn_d_e7 == 0x88 && led0.ldn_d_e8 == 0x07 &&
	  leds3.ldn_d_e7 == 0x88 && leds3.ldn_d_e8 == 0x70 &&
	  ledb.ldn_d_e7 == 0x20 && ledb.ldn_d_e8 == 0x05 &&
	  ledoff.ldn_d_e7 == 0x88 && ledoff.ldn_d_e8 == 0x00,
	  "JFP1 Power LED matches OEM 49_NCT6687DPeiInit & 290_PowerLed across Solid/S3/Blink/Off");

	/* 4. 4-Mode Onboard Wi-Fi 6E & Bluetooth */
	C(!ms7d98_wifi_pcie_enabled(0) && !ms7d98_bt_usb_enabled(0) &&
	   ms7d98_wifi_pcie_enabled(1) &&  ms7d98_bt_usb_enabled(1) &&
	   ms7d98_wifi_pcie_enabled(2) && !ms7d98_bt_usb_enabled(2) &&
	  !ms7d98_wifi_pcie_enabled(3) &&  ms7d98_bt_usb_enabled(3),
	  "4-mode Onboard Wi-Fi/BT decodes Disabled(0), Both(1), Wi-Fi Only(2), BT Only(3)");

	/* 5. MSI CPU Cooler Tuning PL1/PL2 & VR IccMax (regression check for 219W PL2 & 15-bit RAPL mask) */
	uint16_t pl1 = 0, pl2 = 0;
	ms7d98_resolve_cooler_pl(MS7D98_COOLER_INTEL_DEFAULT, 0, 0, 65, 219, &pl1, &pl2);
	C(pl1 == 65 && pl2 == 219 &&
	  ms7d98_resolve_cooler_icc_max_quarter_amp(MS7D98_COOLER_INTEL_DEFAULT, 279 * 4) == 279 * 4,
	  "Cooler Tuning = Boxed Cooler preserves exact i7-14700F 65W PL1 / 219W PL2 / 279A IccMax");

	ms7d98_resolve_cooler_pl(MS7D98_COOLER_TOWER_AIR, 0, 0, 65, 219, &pl1, &pl2);
	C(pl1 == 253 && pl2 == 253 &&
	  ms7d98_resolve_cooler_icc_max_quarter_amp(MS7D98_COOLER_TOWER_AIR, 279 * 4) == 307 * 4 &&
	  ms7d98_resolve_cooler_icc_max_quarter_amp(MS7D98_COOLER_TOWER_AIR, 160 * 4) == 160 * 4,
	  "Cooler Tuning = Tower Air sets 253W/253W & raises 8P IccMax to 307A without over-driving 65W i5/i3");

	ms7d98_resolve_cooler_pl(MS7D98_COOLER_WATER, 0, 0, 65, 219, &pl1, &pl2);
	C(pl1 == 4095 && pl2 == 4095 && (pl1 * 8U) <= 0x7fffU && (pl2 * 8U) <= 0x7fffU &&
	  ms7d98_resolve_cooler_icc_max_quarter_amp(MS7D98_COOLER_WATER, 279 * 4) == 307 * 4,
	  "Cooler Tuning = Water Cooler sets 4095W/4095W (fits 15-bit 1/8W PKG_POWER_LIMIT_MASK without wrap)");

	ms7d98_resolve_cooler_pl(MS7D98_COOLER_CUSTOM, 0, 0, 65, 219, &pl1, &pl2);
	C(pl1 == 65 && pl2 == 219, "Cooler Tuning = Custom with 0/0 preserves SKU defaults");

	ms7d98_resolve_cooler_pl(MS7D98_COOLER_CUSTOM, 180, 120, 65, 219, &pl1, &pl2);
	C(pl1 == 180 && pl2 == 180, "Cooler Tuning = Custom enforces PL2 >= PL1");

	ms7d98_resolve_cooler_pl(MS7D98_COOLER_CUSTOM, 10, 9999, 65, 219, &pl1, &pl2);
	C(pl1 == 35 && pl2 == 4095, "Cooler Tuning = Custom clamps [35W, 4095W]");

	/* 6. NCT6687D Smart Fan IV Presets */
	uint8_t ft[7];
	uint16_t fs[7];
	C(!ms7d98_get_fan_curve(MS7D98_FAN_DEFAULT, false, ft, fs),
	  "Fan Profile = Default keeps stock devicetree Smart Fan IV table");
	int fan_ok = 1;
	for (unsigned int p = 1; p <= 3; p++) {
		for (int pump = 0; pump <= 1; pump++) {
			fan_ok &= ms7d98_get_fan_curve(p, pump != 0, ft, fs);
			for (int i = 0; i < 7; i++) {
				fan_ok &= (ft[i] >= 30 && ft[i] <= 100 && fs[i] >= 15 && fs[i] <= 100);
				if (i > 0)
					fan_ok &= (ft[i] >= ft[i - 1] && fs[i] >= fs[i - 1]);
			}
		}
	}
	C(fan_ok, "Fan Profiles Silent/Performance/Full produce monotonic valid temp & PWM curves");

	/* 7. RTC Alarm BCD/Binary Encoder & Wake Masks */
	C(ms7d98_encode_rtc_field(23, 23, false) == 0x23 &&
	  ms7d98_encode_rtc_field(59, 59, false) == 0x59 &&
	  ms7d98_encode_rtc_field(31, 31, false) == 0x31 &&
	  ms7d98_encode_rtc_field(45, 31, false) == 0x00 &&
	  ms7d98_encode_rtc_field(23, 23, true) == 23,
	  "RTC alarm encoder converts BCD/binary and clamps out-of-range fields");

	struct ms7d98_wake_masks wm = ms7d98_calc_wake_masks(true, true, true, true, true);
	C(!wm.enable_pcie_wake && !wm.enable_pme_b0 && !wm.program_rtc_alarm && wm.disable_rtc_wake,
	  "Wake masks: ErP Ready blocks PCIe, USB, and RTC wake on S4/S5 entry");

	wm = ms7d98_calc_wake_masks(true, true, true, true, false);
	C(wm.enable_pcie_wake && wm.enable_pme_b0 && wm.program_rtc_alarm && !wm.disable_rtc_wake,
	  "Wake masks: ErP Ready still allows S3 suspend-to-RAM wake events");

	wm = ms7d98_calc_wake_masks(false, false, true, false, true);
	C(!wm.enable_pcie_wake && wm.enable_pme_b0 && !wm.program_rtc_alarm && !wm.disable_rtc_wake,
	  "Wake masks: Resume By USB enables PME_B0 without enabling PCIe wake or clearing OS RTC_EN");

	/* 8. Custom 4-Point Smart Fan IV Curve & Thermal Safety Clamping */
	struct ms7d98_custom_fan_points cpts = {
		.temp_c = { 60, 45, 75, 82 }, /* intentionally unsorted P2 < P1 */
		.pwm_pct = { 40, 20, 65, 75 },
		.pump_pwm_pct = 15, /* below 40% minimum */
	};
	ms7d98_build_custom_fan_curve(&cpts, false, ft, fs);
	int cfan_ok = (ft[5] >= 95 && fs[5] >= 90 && ft[6] == 100 && fs[6] == 100);
	for (int i = 1; i < 7; i++)
		cfan_ok &= (ft[i] >= ft[i - 1] && fs[i] >= fs[i - 1]);
	ms7d98_build_custom_fan_curve(&cpts, true, ft, fs);
	cfan_ok &= (fs[0] == 40 && fs[6] == 100);
	C(cfan_ok, "Custom 4-point Smart Fan IV enforces monotonicity, >=90%@95C/100%@100C, and >=40% pump floor");

	/* 9. Live Hardware Monitor NCT6687D Sensor Scaling (verified vs live MS-7D98 silicon bytes) */
	C(ms7d98_scale_board_rail_mv(MS7D98_RAIL_12V, 0x3f, 0xa0) == 12216 &&
	  ms7d98_scale_board_rail_mv(MS7D98_RAIL_5V, 0x3f, 0x60) == 5070 &&
	  ms7d98_scale_board_rail_mv(MS7D98_RAIL_VCORE, 0x50, 0x60) == 1286 &&
	  ms7d98_scale_board_rail_mv(MS7D98_RAIL_DRAM, 0x23, 0x20) == 1124 &&
	  ms7d98_scale_board_rail_mv(MS7D98_RAIL_CPUSA, 0x38, 0x20) == 898 &&
	  ms7d98_scale_board_rail_mv(MS7D98_RAIL_3V3, 0xd0, 0xc0) == 3340 &&
	  ms7d98_ec_duty_to_pct(0x33) == 20 && ms7d98_ec_duty_to_pct(0xff) == 100,
	  "NCT6687D EC Page 1 voltage & PWM scaling matches live MS-7D98 silicon measurements");

	/* 10. CPU Lite Load Modes 1..19 + Watchdog Bypass */
	uint16_t ac_ll = 0, dc_ll = 0;
	C(!ms7d98_resolve_cpu_lite_load(0, 0, 0, false, 110, 110, &ac_ll, &dc_ll) &&
	  ac_ll == 110 && dc_ll == 110,
	  "CPU Lite Load = Auto keeps Intel SKU AC/DC loadline untouched");
	C(ms7d98_resolve_cpu_lite_load(9, 0, 0, false, 110, 110, &ac_ll, &dc_ll) &&
	  ac_ll == 85 && dc_ll == 110 &&
	  ms7d98_resolve_cpu_lite_load(9, 0, 0, false, 170, 170, &ac_ll, &dc_ll) &&
	  ac_ll == 85 && dc_ll == 110 &&
	  ms7d98_resolve_cpu_lite_load(12, 0, 0, false, 170, 170, &ac_ll, &dc_ll) &&
	  ac_ll == 110 && dc_ll == 110,
	  "CPU Lite Load = Modes 9 & 12 anchor DC=1.10 mOhm to RT3628AE VRM even if SKU default is 1.70 mOhm");
	C(ms7d98_resolve_cpu_lite_load(18, 0, 0, false, 110, 110, &ac_ll, &dc_ll) &&
	  ac_ll == 170 && dc_ll == 170,
	  "CPU Lite Load = Mode 18 raises AC/DC to 1.70/1.70 mOhm");
	C(ms7d98_resolve_cpu_lite_load(19, 65, 105, false, 110, 110, &ac_ll, &dc_ll) &&
	  ac_ll == 65 && dc_ll == 105,
	  "CPU Lite Load = Custom Manual programs exact AC/DC 0.01 mOhm values");
	C(!ms7d98_resolve_cpu_lite_load(1, 0, 0, true, 110, 110, &ac_ll, &dc_ll) &&
	  ac_ll == 110 && dc_ll == 110,
	  "CPU Lite Load: CMOS watchdog recovery safely bypasses undervolt back to Intel default");

	/* 11. Memory Try It!, Active P/E Core Clamping, & 6-bit TCC Thermal Offset */
	struct ms7d98_ddr5_preset pr;
	int try_ok = !ms7d98_get_mem_try_it_preset(0, &pr) && !ms7d98_get_mem_try_it_preset(99, &pr);
	for (unsigned int k = 1; k <= MS7D98_TRY_IT_MAX; k++)
		try_ok &= ms7d98_get_mem_try_it_preset(k, &pr) && pr.freq_mts >= 4800 && pr.vdd_mv <= 1400;
	C(try_ok, "All 9 Memory Try It! DDR5 presets validate cleanly");

	C(ms7d98_clamp_active_p_cores(0, false) == 0xff &&
	  ms7d98_clamp_active_p_cores(4, false) == 4 &&
	  ms7d98_clamp_active_p_cores(4, true) == 0xff &&
	  ms7d98_clamp_active_e_cores(0, false) == 0 &&
	  ms7d98_clamp_active_e_cores(8, false) == 8 &&
	  ms7d98_clamp_active_e_cores(0, true) == 0xff,
	  "Active P-Core/E-Core clamps keep >=1 P-core, allow 0 E-cores, and reset on recovery");

	C(ms7d98_calc_tcc_offset(100, 100) == 0 &&
	  ms7d98_calc_tcc_offset(80, 100) == 20 &&
	  ms7d98_calc_tcc_offset(70, 100) == 30 &&
	  ms7d98_calc_tcc_offset(40, 100) == 35,
	  "TCC thermal offset supports full 6-bit Raptor Lake range (70C..100C)");

	/* 12. OEM Mystic Light 1462:7d98 64B Master Switch Commands & 185B Feature Report 0x52 */
	uint8_t cmd[64];
	ms7d98_build_mystic_cmd(MS7D98_MYSTIC_CMD_HANDSHAKE, false, cmd);
	int cmd_ok = (cmd[0] == 0x01 && cmd[1] == 0xb0 && cmd[6] == 0x00);
	ms7d98_build_mystic_cmd(MS7D98_MYSTIC_CMD_QUERY_ENABLE, true, cmd);
	cmd_ok &= (cmd[0] == 0x01 && cmd[1] == 0xba && cmd[6] == 0x00);
	ms7d98_build_mystic_cmd(MS7D98_MYSTIC_CMD_SET_ENABLE, true, cmd);
	cmd_ok &= (cmd[0] == 0x01 && cmd[1] == 0xbb && cmd[6] == 0x01);
	ms7d98_build_mystic_cmd(MS7D98_MYSTIC_CMD_SET_ENABLE, false, cmd);
	cmd_ok &= (cmd[0] == 0x01 && cmd[1] == 0xbb && cmd[6] == 0x00);
	for (int i = 7; i < 64; i++)
		cmd_ok &= (cmd[i] == 0x00);
	C(cmd_ok, "Mystic Light 64B HID commands match OEM 152_SioProtocol (01 b0 / 01 ba / 01 bb)");

	static const uint8_t live_factory_52[185] = {
		0x52,
		0x19, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x1a, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x1a, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x1a, 0xff, 0x00, 0x00, 0x28, 0xff, 0x00, 0x00, 0x00, 0x00, 0x64,
		0x1a, 0xff, 0x00, 0x00, 0x28, 0xff, 0x00, 0x00, 0x00, 0x00, 0x64,
		0x00, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x80, 0x00, 0x0c,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x1a, 0xff, 0x00, 0x00, 0xa8, 0xff, 0x00, 0x00, 0x01, 0x04,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x00, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x19, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x00, 0x00,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x05,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x05,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x05,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x05,
		0x00,
	};
	uint8_t r52[185], r52_rt[185];
	struct ms7d98_mystic_cfg sync_cfg = {
		.enable = true,
		.ctrl_mode = MS7D98_RGB_CTRL_SYNC_ALL,
		.sync = { .mode = MS7D98_RGB_KEEP_OS, .brightness = 10 },
	};
	struct ms7d98_mystic_cfg bad_cfg = sync_cfg;
	bad_cfg.sync.mode = 99;
	C(!ms7d98_build_mystic_report52(&sync_cfg, live_factory_52, true, r52) &&
	  !ms7d98_build_mystic_report52(&bad_cfg, live_factory_52, true, r52),
	  "Mystic Light Keep-OS & invalid modes skip Feature 0x52 overwrite");

	sync_cfg.sync = (struct ms7d98_mystic_zone_cfg){
		.mode = MS7D98_RGB_RAINBOW_WAVE, .speed = 0, .brightness = 10
	};
	C(ms7d98_build_mystic_report52(&sync_cfg, NULL, false, r52) &&
	  memcmp(r52, live_factory_52, 185) == 0,
	  "Mystic Light Rainbow Wave 100% matches live MS-7D98 factory 185-byte Feature 0x52 byte-for-byte");

	uint8_t custom_leds[185];
	memcpy(custom_leds, live_factory_52, 185);
	custom_leds[41] = 36;
	custom_leds[52] = 72;
	sync_cfg.sync = (struct ms7d98_mystic_zone_cfg){
		.mode = MS7D98_RGB_STATIC,
		.color_preset = MS7D98_RGB_COLOR_CYBER_CYAN,
		.speed = 1,
		.brightness = 6,
	};
	C(ms7d98_build_mystic_report52(&sync_cfg, custom_leds, true, r52) &&
	  r52[0] == 0x52 && r52[1] == 0x01 && r52[2] == 0x00 && r52[3] == 0xff && r52[4] == 0xff &&
	  r52[5] == ((6 << 2) | 1) && r52[31] == 0x01 && r52[41] == 36 && r52[52] == 72 &&
	  r52[74] == 0x01 && r52[78] == (0x80 | (6 << 2) | 1) && r52[82] == 0x81 && r52[184] == 0x01,
	  "Mystic Light Static Cyan 60% sets RGB/sync flags, preserves ARGB LED counts (36/72), and sets save=1");

	sync_cfg.sync = (struct ms7d98_mystic_zone_cfg){
		.mode = MS7D98_RGB_RAINBOW_WAVE, .speed = 0, .brightness = 10
	};
	C(ms7d98_build_mystic_report52(&sync_cfg, r52, false, r52_rt) &&
	  r52_rt[41] == 36 && r52_rt[52] == 72 &&
	  r52_rt[1] == 0x19 && r52_rt[31] == 0x1a && r52_rt[74] == 0x1a && r52_rt[82] == 0x01 &&
	  r52_rt[53] == 0x00 && r52_rt[124] == 0x00,
	  "Mystic Light transition Static Cyan -> Rainbow Wave cleanly restores factory zones & ARGB counts");

	/* 13. Dedicated Mystic Light RGB Page: Custom 0-255 R/G/B, Speed, Independent Per-Header, & LED Counts */
	struct ms7d98_mystic_cfg mcfg = {
		.enable = true,
		.ctrl_mode = MS7D98_RGB_CTRL_PER_HEADER,
		.jrgb1  = { .mode = MS7D98_RGB_STATIC,    .color_preset = MS7D98_RGB_COLOR_CUSTOM, .r = 12, .g = 34, .b = 56, .speed = 1, .brightness = 8 },
		.jargb1 = { .mode = MS7D98_RGB_BREATHING, .color_preset = MS7D98_RGB_COLOR_EMERALD_GREEN, .speed = 2, .brightness = 6 },
		.jargb2 = { .mode = MS7D98_RGB_RAINBOW_WAVE, .speed = 0, .brightness = 10 },
		.jargb1_leds = 40,
		.jargb2_leds = 80,
	};
	uint8_t r52_ind[185];
	C(ms7d98_build_mystic_report52(&mcfg, live_factory_52, false, r52_ind) &&
	  r52_ind[74 + 0] == 0x00 && r52_ind[74 + 8] == 0x00 &&
	  r52_ind[1] == 0x01 && r52_ind[2] == 12 && r52_ind[3] == 34 && r52_ind[4] == 56 &&
	  r52_ind[5] == ((8 << 2) | 1) && r52_ind[9] == 0x80 &&
	  r52_ind[31] == 0x02 && r52_ind[32] == 0x00 && r52_ind[33] == 0xff && r52_ind[34] == 0x20 &&
	  r52_ind[35] == ((6 << 2) | 2) && r52_ind[39] == 0x80 && r52_ind[41] == 40 &&
	  r52_ind[42] == 0x1a && r52_ind[46] == ((10 << 2) | 0) && r52_ind[50] == 0x00 && r52_ind[52] == 80 &&
	  r52_ind[184] == 0x00,
	  "Mystic Light Per-Header mode disables global sync, sets custom 0-255 RGB, speed, and 40/80 ARGB LEDs");

	mcfg.ctrl_mode = MS7D98_RGB_CTRL_PASSTHROUGH;
	C(!ms7d98_build_mystic_report52(&mcfg, live_factory_52, true, r52_ind),
	  "Mystic Light Passthrough (WebHID / OpenRGB) mode leaves Feature 0x52 untouched");

	/* 14. Runtime Resizable BAR Sizing, Per-Slot PCIe Speed Clamping, & 1-Shot Intel PTT State Machine */
	C(ms7d98_resolve_rebar_bits(MS7D98_REBAR_DISABLED, 35) == 0 &&
	  ms7d98_resolve_rebar_bits(MS7D98_REBAR_AUTO_32G, 35) == 35 &&
	  ms7d98_resolve_rebar_bits(MS7D98_REBAR_CAP_16G, 35) == 34 &&
	  ms7d98_resolve_rebar_bits(MS7D98_REBAR_CAP_8G, 35) == 33 &&
	  ms7d98_resolve_rebar_bits(MS7D98_REBAR_CAP_16G, 32) == 32,
	  "Resizable BAR resolver maps Disabled/8G/16G/32G accurately and respects build ceiling");

	C(ms7d98_clamp_pcie_gen_speed(0) == 0 &&
	  ms7d98_clamp_pcie_gen_speed(3) == 3 &&
	  ms7d98_clamp_pcie_gen_speed(4) == 4 &&
	  ms7d98_clamp_pcie_gen_speed(9) == 0,
	  "Per-slot PCIe speed clamp permits Auto (0) and Gen1..Gen4 (1..4)");

	bool want_ptt = false;
	uint8_t next_att = 0xff;
	C(ms7d98_should_toggle_ptt(MS7D98_TPM_INTEL_PTT, false, false, 0, &want_ptt, &next_att) &&
	  want_ptt == true && next_att == 2,
	  "Intel PTT: triggers 1-shot CSME enable (code 2) when PTT is requested but inactive");
	C(!ms7d98_should_toggle_ptt(MS7D98_TPM_INTEL_PTT, false, false, 2, &want_ptt, &next_att) &&
	  want_ptt == true && next_att == 2,
	  "Intel PTT: 1-shot guard blocks infinite global-reset loop if CSME rejects PTT");
	C(!ms7d98_should_toggle_ptt(MS7D98_TPM_INTEL_PTT, true, false, 2, &want_ptt, &next_att) &&
	  want_ptt == true && next_att == 0,
	  "Intel PTT: clears retry latch and skips HECI (0 ms) once CRB hardware is active");
	C(!ms7d98_should_toggle_ptt(MS7D98_TPM_INTEL_PTT, false, true, 0, &want_ptt, &next_att) &&
	  next_att == 0,
	  "Intel PTT: never triggers CSME global reset during S3 resume");
	C(ms7d98_should_toggle_ptt(MS7D98_TPM_DISABLED, true, false, 0, &want_ptt, &next_att) &&
	  want_ptt == false && next_att == 1,
	  "Intel PTT: triggers 1-shot CSME disable (code 1) when TPM is disabled while PTT is active");

	/* 15. Native BIOS ENE SMBus DDR5 / DDR4 DRAM RGB Verification & Protocol (G.Skill Trident Z / Z5) */
	static const uint8_t good_sig[16] = {
		0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
		0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f
	};
	uint8_t bad_sig[16];
	memcpy(bad_sig, good_sig, 16);
	bad_sig[15] = 0xff;
	static const char non_micron[16] = { 0x08, (char)0xdf, (char)0xfa, (char)0x80, 0 };
	static const char is_micron[16] = "Micron-Crucial";
	uint16_t eff_reg = 0;
	uint8_t leds = 0;

	C(!ms7d98_ene_classify_dram(bad_sig, non_micron, "AUDA0-E6K5-0101", 8, 8, &eff_reg, &leds) &&
	  !ms7d98_ene_classify_dram(good_sig, is_micron, "AUDA0-E6K5-0101", 8, 8, &eff_reg, &leds) &&
	  !ms7d98_ene_classify_dram(good_sig, non_micron, "AUMA0-E6K5-0106", 8, 8, &eff_reg, &leds) &&
	  !ms7d98_ene_classify_dram(good_sig, non_micron, "AUDA0-E6K5-0101", 0, 0, &eff_reg, &leds),
	  "ENE DRAM RGB classifier rejects bad 0xA0..0xAF signature, Micron RAM, AUMA mobo/GPU, and 0-LED tables");

	C(ms7d98_ene_classify_dram(good_sig, non_micron, "DIMM_LED-0102", 5, 5, &eff_reg, &leds) &&
	  eff_reg == 0x8010 && leds == 5 &&
	  ms7d98_ene_classify_dram(good_sig, non_micron, "AUDA0-E6K5-0101", 8, 8, &eff_reg, &leds) &&
	  eff_reg == 0x8160 && leds == 8 &&
	  ms7d98_ene_classify_dram(good_sig, non_micron, "AUDA0-E6K5-0205", 0, 10, &eff_reg, &leds) &&
	  eff_reg == 0x8160 && leds == 10 &&
	  ms7d98_ene_bswap16(0x8160) == 0x6081,
	  "ENE DRAM RGB classifier maps Trident Z V1 (0x8010, 5L) & live MS-7D98 / Trident Z5 DDR5 V2 (0x8160, 8-10L)");

	struct ms7d98_mystic_cfg sync_mystic = {
		.enable = true,
		.ctrl_mode = MS7D98_RGB_CTRL_SYNC_ALL,
		.sync = {
			.mode = MS7D98_RGB_STATIC,
			.color_preset = MS7D98_RGB_COLOR_OCEAN_BLUE, /* R=0, G=80, B=255 */
			.speed = 1,
			.brightness = 6, /* 60% -> R=0, G=48, B=153 */
		},
	};
	struct ms7d98_dram_rgb_cfg dcfg = {
		.ctrl_mode = MS7D98_DRAM_RGB_SYNC_MYSTIC,
	};
	struct ms7d98_ene_dram_plan dplan;
	C(ms7d98_build_ene_dram_plan(&sync_mystic, &dcfg, &dplan) &&
	  dplan.ene_mode == MS7D98_ENE_HW_MODE_STATIC &&
	  dplan.ene_speed == 0x02 &&
	  dplan.write_colors &&
	  dplan.r == 0 && dplan.b == 153 && dplan.g == 48,
	  "DRAM RGB Sync mode maps Mystic Light Ocean Blue 60% to ENE R,B,G order (0, 153, 48)");

	sync_mystic.enable = false;
	C(ms7d98_build_ene_dram_plan(&sync_mystic, &dcfg, &dplan) &&
	  dplan.ene_mode == MS7D98_ENE_HW_MODE_OFF &&
	  dplan.write_colors && dplan.r == 0 && dplan.b == 0 && dplan.g == 0,
	  "DRAM RGB Sync mode turns RAM LEDs OFF when Onboard Mystic Light master switch is OFF");

	dcfg.ctrl_mode = MS7D98_DRAM_RGB_PASSTHROUGH;
	C(!ms7d98_build_ene_dram_plan(&sync_mystic, &dcfg, &dplan),
	  "DRAM RGB Passthrough (G.Skill / OpenRGB) mode leaves ENE SMBus registers untouched");

	dcfg.ctrl_mode = MS7D98_DRAM_RGB_INDEPENDENT;
	dcfg.zone = (struct ms7d98_mystic_zone_cfg){
		.mode = MS7D98_DRAM_RGB_CHASE_FADE,
		.color_preset = MS7D98_RGB_COLOR_CUSTOM,
		.r = 200, .g = 100, .b = 50,
		.speed = 2,
		.brightness = 8, /* 80% -> R=160, G=80, B=40 */
	};
	C(ms7d98_build_ene_dram_plan(&sync_mystic, &dcfg, &dplan) &&
	  dplan.ene_mode == MS7D98_ENE_HW_MODE_CHASE_FADE &&
	  dplan.ene_speed == 0x00 &&
	  dplan.write_colors &&
	  dplan.r == 160 && dplan.b == 40 && dplan.g == 80,
	  "DRAM RGB Independent mode programs Custom RGB Chase Fade Fast in exact ENE R,B,G byte order");

	/* 16. JEDEC DDR5 SPD5118 Hub Thermal Sensor (0x51/0x53 MR49:MR50 0.25 C precision) */
	int millic = 0;
	bool neg = false;
	unsigned int deg = 0, tenths = 0;
	C(ms7d98_spd5118_is_hub(0x51, 0x18) &&
	  !ms7d98_spd5118_is_hub(0x51, 0x00) &&
	  !ms7d98_spd5118_is_hub(-1, 0x18) &&
	  !ms7d98_spd5118_decode_millic(0xffffU, &millic),
	  "DDR5 SPD5118: validates JEDEC 0x5118 Device Type ID and rejects invalid 0xFFFF reads");

	C(ms7d98_spd5118_decode_millic(0x0188U, &millic) && millic == 24500 &&
	  (ms7d98_millic_to_deg_tenths(millic, &neg, &deg, &tenths),
	   !neg && deg == 24 && tenths == 5) &&
	  ms7d98_spd5118_decode_millic(0x0178U, &millic) && millic == 23500 &&
	  (ms7d98_millic_to_deg_tenths(millic, &neg, &deg, &tenths),
	   !neg && deg == 23 && tenths == 5),
	  "DDR5 SPD5118: decodes live MS-7D98 DIMMA2 (0x0188 -> 24.5 C) and DIMMB2 (0x0178 -> 23.5 C)");

	/* Negative 2's complement: -5.25 C = -21 * 0.25 C -> 13-bit (-21 & 0x1fff) << 2 = 0x1fac */
	C(ms7d98_spd5118_decode_millic(0x1facU, &millic) && millic == -5250 &&
	  (ms7d98_millic_to_deg_tenths(millic, &neg, &deg, &tenths),
	   neg && deg == 5 && tenths == 3) &&
	  (ms7d98_millic_to_deg_tenths(-30, &neg, &deg, &tenths),
	   !neg && deg == 0 && tenths == 0),
	  "DDR5 SPD5118: decodes negative 13-bit 2's complement temps (-5.25 C -> -5.3 C) without -0.0 C artifact");

	/* 17. MSR_MISC_FEATURE_CONTROL (0x1A4) Per-Core Hardware Prefetchers */
	C(ms7d98_calc_misc_feature_control_lo(0x0000000cU, true, true) == 0x0000000cU &&
	  ms7d98_calc_misc_feature_control_lo(0x0000000cU, false, true) == 0x0000000dU &&
	  ms7d98_calc_misc_feature_control_lo(0x0000000cU, true, false) == 0x0000000eU &&
	  ms7d98_calc_misc_feature_control_lo(0x0000000fU, true, true) == 0x0000000cU,
	  "CPU MSR 0x1A4: toggles L2 Streamer & Adjacent Cache Line Prefetch while preserving DCU bits");

	/* 18. Hybrid P-Core & E-Core Turbo Ratio Limit Builder (Locked i7-14700F & Unlocked -K OC) */
	const uint64_t rpl_14700f_trl = 0x3535353535353636ULL;
	const uint64_t rpl_14700f_trc = 0x0807060504030201ULL;
	uint8_t out_r[8] = { 0 }, out_c[8] = { 0 };

	C(!ms7d98_build_turbo_ratio_limits(rpl_14700f_trl, rpl_14700f_trc, 58, 30, 62, 0, out_r, out_c),
	  "Turbo Ratio Limit: locked non-K CPU (oc_bins=0) safely ignores request above fused 54x/53x");

	C(ms7d98_build_turbo_ratio_limits(rpl_14700f_trl, rpl_14700f_trc, 50, 30, 62, 0, out_r, out_c) &&
	  out_r[0] == 50 && out_r[1] == 50 && out_r[7] == 50 &&
	  out_c[0] == 1 && out_c[7] == 8,
	  "Turbo Ratio Limit: caps locked i7-14700F P-cores cleanly from 54x/53x down to 50x (5.0 GHz)");

	C(ms7d98_build_turbo_ratio_limits(rpl_14700f_trl, rpl_14700f_trc, 57, 30, 62, 7, out_r, out_c) &&
	  out_r[0] == 57 && out_r[7] == 57 && out_c[0] == 1 && out_c[7] == 8,
	  "Turbo Ratio Limit: raises unlocked -K CPU (oc_bins=7) all-core P-core ratio to 57x (5.7 GHz)");

	C(ms7d98_build_turbo_ratio_limits(0x000000000000002aULL, 0x000000000000000cULL,
					   38, 24, 48, 0, out_r, out_c) &&
	  out_r[0] == 38 && out_c[0] == 12 && out_r[1] == 0 && out_c[1] == 0,
	  "Turbo Ratio Limit: caps live i7-14700F 12-E-core Atom bucket (MSR 0x650/0x651) from 42x to 38x");

	C(!ms7d98_build_turbo_ratio_limits(0x000000000000001aULL, 0x0000000000000004ULL,
					   30, 30, 62, 0, out_r, out_c) &&
	  out_r[0] == 26,
	  "Turbo Ratio Limit: low-fused locked SKU (26x < min_ratio 30x) never exceeds fused ceiling");

	return fails;
}
EOF

cc -Wall -Wextra -Werror -O2 -I"$TMP/inc" -I"$MB" \
	"$TMP/test_mem.c" "$MB/mem_options.c" "$MB/mem_recovery.c" "$MB/peg_speed.c" \
	-o "$TMP/test_mem"

cc -Wall -Wextra -Werror -O2 -I"$TMP/inc" -I"$MB" \
	"$TMP/test_peg.c" "$MB/mem_recovery.c" "$MB/peg_speed.c" \
	-o "$TMP/test_peg"

cc -Wall -Wextra -Werror -O2 -I"$MB" \
	"$TMP/test_oem.c" \
	-o "$TMP/test_oem"

OUT_LOG="$TMP/unit_out.log"
{
	echo "=== Running Memory Options & Recovery Unit Tests ==="
	"$TMP/test_mem"
	echo "=== Running PCI_E1 Gen5 Fallback Unit Tests ==="
	"$TMP/test_peg"
	echo "=== Running OEM MSI Hardware & Power Feature Unit Tests ==="
	"$TMP/test_oem"
} | tee "$OUT_LOG"

PASS_COUNT="$(grep -c '^PASS  ' "$OUT_LOG")"
echo "Layer 4 Unit Tests: ALL ${PASS_COUNT} ASSERTIONS PASSED"
