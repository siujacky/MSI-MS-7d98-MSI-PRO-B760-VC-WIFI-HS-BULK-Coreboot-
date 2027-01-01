/* SPDX-License-Identifier: GPL-2.0-only */

#include <console/console.h>
#include <intelblocks/pmclib.h>
#include <option.h>
#include <soc/pm.h>
#include <soc/romstage.h>
#include <string.h>
#include <types.h>
#include "mem_options.h"
#include "mem_recovery.h"
#include "oem_features.h"

enum {
	PROFILE_JEDEC = 0,
	PROFILE_CUSTOM = 1,
	PROFILE_XMP1 = 2,
	PROFILE_XMP2 = 3,
};

/* Everything defaults to 0, which leaves the respective UPD at FSP's default */
struct mem_options {
	uint32_t try_it;
	uint32_t profile;
	uint32_t max_freq;
	uint32_t safe_training;
	uint32_t sagv_off;
	uint32_t gear;
	uint32_t nmode;
	uint32_t no_power_down;
	uint32_t vdd_mv;
	uint32_t vddq_mv;
	uint32_t vpp_mv;
	uint32_t rmt;
	uint32_t train_trace;
	uint32_t tcl;
	uint32_t trcd_trp;
	uint32_t tras;
	uint32_t trfc;
	uint32_t trefi;
	uint32_t tcwl;
	uint32_t tfaw;
	uint32_t twr;
	uint32_t trrd;
	uint32_t trtp;
	uint32_t twtr;
	/* Extended Raptor Lake DDR5 sub-timings */
	uint32_t trfcpb;
	uint32_t trfc2;
	uint32_t trfc4;
	uint32_t trrd_l;
	uint32_t trrd_s;
	uint32_t twtr_l;
	uint32_t twtr_s;
	/* Unified CMOS watchdog tag covering CPU Lite Load / Undervolt / Core overrides */
	uint32_t cpu_oc_tag;
	/* Not a setting, toggled by the user to leave recovery without changing one */
	uint32_t retry;
};

static uint32_t fnv1a(uint32_t hash, const void *data, size_t len)
{
	const uint8_t *p = data;

	while (len--)
		hash = (hash ^ *p++) * 16777619U;

	return hash;
}

/* Values outside of what the menu offers are treated as "Auto" */
static uint32_t get_ranged(const char *name, uint32_t min, uint32_t max)
{
	const uint32_t val = get_uint_option(name, 0);

	if (!val)
		return 0;

	if (val < min || val > max) {
		printk(BIOS_WARNING, "MEM: ignoring %s=%u\n", name, val);
		return 0;
	}

	return val;
}

static uint32_t read_cpu_oc_watchdog_tag(void)
{
	const uint32_t lite = get_uint_option("cpu_lite_load", 0);
	const uint32_t active_e = get_uint_option("active_e_cores", 0xff);
	const uint32_t vals[] = {
		lite,
		(lite == MS7D98_LITE_LOAD_CUSTOM) ? get_uint_option("cpu_ac_loadline", 0) : 0U,
		(lite == MS7D98_LITE_LOAD_CUSTOM) ? get_uint_option("cpu_dc_loadline", 0) : 0U,
		get_uint_option("cpu_vcore_offset", 0),
		get_uint_option("cpu_ia_cep", 0),
		!get_uint_option("cpu_uvp", 1),
		get_uint_option("cpu_vr_vlimit_mv", 0),
		get_uint_option("active_p_cores", 0),
		(active_e != 0xffU) ? (active_e + 1U) : 0U,
		get_ranged("pcore_max_ratio", 30, 62),
		get_ranged("ecore_max_ratio", 24, 48),
		get_ranged("max_ring_ratio", 30, 54),
		get_ranged("avx2_ratio_offset", 1, 15),
	};
	bool any = false;

	for (size_t i = 0; i < ARRAY_SIZE(vals); i++) {
		if (vals[i] != 0) {
			any = true;
			break;
		}
	}
	if (!any)
		return 0;

	const uint32_t h = fnv1a(2166136261U, vals, sizeof(vals));
	return h ? h : 1U;
}

static void read_options(struct mem_options *o)
{
	struct ms7d98_ddr5_preset preset;

	memset(o, 0, sizeof(*o));

	o->try_it = get_ranged("mem_try_it", 1, MS7D98_TRY_IT_MAX);
	o->profile = get_ranged("mem_profile", PROFILE_CUSTOM, PROFILE_XMP2);
	o->max_freq = get_ranged("mem_max_freq", 3200, 6800);
	o->safe_training = get_ranged("mem_safe_training", 1, 1);
	o->sagv_off = !get_uint_option("mem_sagv", 1);
	o->gear = get_ranged("mem_gear", 2, 4);
	if (o->gear == 3)
		o->gear = 0;
	o->nmode = get_ranged("mem_nmode", 1, 2);
	o->no_power_down = get_ranged("mem_no_power_down", 1, 1);
	o->vdd_mv = get_ranged("mem_vdd_mv", 1100, 1435);
	o->vddq_mv = get_ranged("mem_vddq_mv", 1100, 1435);
	o->vpp_mv = get_ranged("mem_vpp_mv", 1800, 1950);
	o->rmt = get_ranged("mem_rmt", 1, 1);
	o->train_trace = get_ranged("mem_train_trace", 1, 1);
	o->cpu_oc_tag = read_cpu_oc_watchdog_tag();
	o->retry = get_uint_option("mem_retry", 0);

	/* "Memory Try It!" applies a complete one-click DDR5 preset */
	if (ms7d98_get_mem_try_it_preset(o->try_it, &preset)) {
		o->profile = PROFILE_CUSTOM;
		if (!o->max_freq || o->max_freq > preset.freq_mts)
			o->max_freq = preset.freq_mts;
		if (!o->vdd_mv)
			o->vdd_mv = preset.vdd_mv;
		if (!o->vddq_mv)
			o->vddq_mv = preset.vdd_mv;
		if (!o->nmode)
			o->nmode = preset.nmode;
		o->tcl = preset.tcl;
		o->trcd_trp = preset.trcd_trp;
		o->tras = preset.tras;
		o->tcwl = preset.tcwl;
		return;
	}

	if (o->profile != PROFILE_CUSTOM)
		return;

	o->tcl = get_ranged("mem_tcl", 22, 64);
	o->trcd_trp = get_ranged("mem_trcd_trp", 22, 63);
	o->tras = get_ranged("mem_tras", 32, 128);
	o->trfc = get_ranged("mem_trfc", 100, 1023);
	o->trefi = get_ranged("mem_trefi", 1000, 65535);
	o->tcwl = get_ranged("mem_tcwl", 20, 64);
	o->tfaw = get_ranged("mem_tfaw", 16, 63);
	o->twr = get_ranged("mem_twr", 10, 40);
	o->trrd = get_ranged("mem_trrd", 4, 15);
	o->trtp = get_ranged("mem_trtp", 4, 15);
	o->twtr = get_ranged("mem_twtr", 4, 28);
	o->trfcpb = get_ranged("mem_trfcpb", 60, 65535);
	o->trfc2 = get_ranged("mem_trfc2", 60, 65535);
	o->trfc4 = get_ranged("mem_trfc4", 60, 65535);
	o->trrd_l = get_ranged("mem_trrd_l", 4, 80);
	o->trrd_s = get_ranged("mem_trrd_s", 4, 80);
	o->twtr_l = get_ranged("mem_twtr_l", 4, 127);
	o->twtr_s = get_ranged("mem_twtr_s", 4, 50);
}

/* Identifies the combination of settings and installed DIMMs */
static uint16_t config_hash(const struct mem_options *o, const FSP_M_CONFIG *m_cfg)
{
	const uint32_t spd[] = {
		m_cfg->MemorySpdPtr000,
		m_cfg->MemorySpdPtr001,
		m_cfg->MemorySpdPtr100,
		m_cfg->MemorySpdPtr101,
	};
	uint32_t hash = fnv1a(2166136261U, o, sizeof(*o));

	for (size_t i = 0; i < ARRAY_SIZE(spd); i++) {
		const uint8_t present = spd[i] != 0;

		hash = fnv1a(hash, &present, sizeof(present));
		if (present)
			hash = fnv1a(hash, (const void *)(uintptr_t)spd[i],
				     m_cfg->MemorySpdDataLen);
	}

	return (hash >> 16) ^ (hash & 0xffff);
}

static bool is_custom(const struct mem_options *o)
{
	struct mem_options def = {
		.train_trace = o->train_trace,
		.retry = o->retry,
	};

	return memcmp(o, &def, sizeof(def)) != 0;
}

static void recovery_options(struct mem_options *o, enum mem_level level)
{
	const bool last_resort = level == MEM_LEVEL_LAST_RESORT;

	*o = (struct mem_options) {
		.max_freq = last_resort ? 3200 : 3600,
		.safe_training = 1,
		.sagv_off = 1,
		.gear = last_resort ? 2 : 0,
		.nmode = 2,
		.no_power_down = 1,
		.rmt = 0,
		.train_trace = o->train_trace,
	};
}

static void fill_upds(FSP_M_CONFIG *m_cfg, const struct mem_options *o)
{
	m_cfg->SpdProfileSelected = o->profile;
	if (o->profile != PROFILE_JEDEC)
		m_cfg->OCSafeMode = 1;

	if (o->max_freq) {
		m_cfg->DdrFreqLimit = o->max_freq;
		m_cfg->DdrSpeedControl = 1;
	}
	if (o->safe_training) {
		m_cfg->MrcSafeConfig = 1;
		m_cfg->SafeMode = 1;
	}
	if (o->sagv_off) {
		m_cfg->SaGv = 0;
		/* Only used by FSP when SaGv is disabled */
		m_cfg->GearRatio = o->gear;
	}
	if (o->nmode)
		m_cfg->NModeSupport = o->nmode;
	if (o->no_power_down)
		m_cfg->PowerDownMode = 0;
	if (o->vdd_mv)
		m_cfg->VddVoltage = o->vdd_mv;
	if (o->vddq_mv || o->vdd_mv)
		m_cfg->VddqVoltage = o->vddq_mv ? o->vddq_mv : o->vdd_mv;
	if (o->vpp_mv)
		m_cfg->VppVoltage = o->vpp_mv;
	if (o->rmt)
		m_cfg->RMT = 1;
	if (o->train_trace)
		m_cfg->TrainTrace = 1;

	if (o->profile != PROFILE_CUSTOM)
		return;

	m_cfg->tCL = o->tcl;
	m_cfg->tRCDtRP = o->trcd_trp;
	m_cfg->tRAS = o->tras;
	m_cfg->tRFC = o->trfc;
	m_cfg->tREFI = o->trefi;
	m_cfg->tCWL = o->tcwl;
	m_cfg->tFAW = o->tfaw;
	m_cfg->tWR = o->twr;
	m_cfg->tRRD = o->trrd;
	m_cfg->tRTP = o->trtp;
	m_cfg->tWTR = o->twtr;
	m_cfg->tRFCpb = o->trfcpb;
	m_cfg->tRFC2 = o->trfc2;
	m_cfg->tRFC4 = o->trfc4;
	m_cfg->tRRD_L = o->trrd_l;
	m_cfg->tRRD_S = o->trrd_s;
	m_cfg->tWTR_L = o->twtr_l;
	m_cfg->tWTR_S = o->twtr_s;
}

enum mem_level mem_options_apply(FSPM_UPD *mupd)
{
	static const char *const level_names[] = {
		[MEM_LEVEL_USER] = "setup menu",
		[MEM_LEVEL_SAFE] = "RECOVERY (safe)",
		[MEM_LEVEL_LAST_RESORT] = "RECOVERY (last resort)",
	};
	FSP_M_CONFIG *m_cfg = &mupd->FspmConfig;
	FSPM_ARCH_UPD *arch_upd = &mupd->FspmArchUpd;
	const bool s3wake = arch_upd->BootMode == FSP_BOOT_ON_S3_RESUME;
	struct mem_attempt attempt = { .level = MEM_LEVEL_USER };
	struct mem_options opts;

	read_options(&opts);
	const uint16_t hash = config_hash(&opts, m_cfg);

	if (!get_uint_option("mem_recovery", 1)) {
		if (!s3wake)
			attempt.retrain = mem_recovery_clear(hash);
	} else if (s3wake) {
		/* Resume with whatever the memory was trained with */
		attempt.level = mem_recovery_level();
	} else {
		const bool rtc_lost = pmc_get_power_state()->gen_pmcon_b & RTC_BATTERY_DEAD;

		attempt = mem_recovery_begin(hash, is_custom(&opts),
					     rtc_lost);
	}

	if (attempt.level != MEM_LEVEL_USER)
		recovery_options(&opts, attempt.level);

	fill_upds(m_cfg, &opts);

	/* Training data of other settings must not be reused */
	if (!s3wake && (attempt.retrain || !get_uint_option("mem_fast_boot", 1))) {
		m_cfg->MrcFastBoot = 0;
		arch_upd->NvsBufferPtr = 0;
		arch_upd->BootMode = FSP_BOOT_WITH_FULL_CONFIGURATION;
	}

	printk(BIOS_INFO, "MEM: using %s: try_it %u, profile %u, limit %u MT/s, SaGv %u, gear %u, %uN, "
	       "VDD %u mV, VDDQ %u mV, VPP %u mV, RMT %u, Trace %u%s\n",
	       level_names[attempt.level], opts.try_it, m_cfg->SpdProfileSelected,
	       m_cfg->DdrFreqLimit, m_cfg->SaGv, m_cfg->GearRatio, m_cfg->NModeSupport,
	       m_cfg->VddVoltage, m_cfg->VddqVoltage, m_cfg->VppVoltage,
	       m_cfg->RMT, m_cfg->TrainTrace,
	       arch_upd->NvsBufferPtr ? "" : ", full training");
	return attempt.level;
}
