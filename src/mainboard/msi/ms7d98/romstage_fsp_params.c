/* SPDX-License-Identifier: GPL-2.0-only */

#include <console/console.h>
#include <cpu/x86/msr.h>
#include <delay.h>
#include <gpio.h>
#include <intelblocks/msr.h>
#include <option.h>
#include <soc/meminit.h>
#include <soc/romstage.h>
#include <string.h>
#include <types.h>
#include "gpio.h"
#include "mem_options.h"
#include "mem_recovery.h"
#include "oem_features.h"
#include "peg_speed.h"

#define FSP_CLK_NOTUSED			0xFF
#define FSP_CLK_FREE_RUNNING		0x80

/* PCH RP indices (0-based): RP1 = RTL8125 2.5GbE, RP15 = M2_3 RTL8852CE Wi-Fi */
#define PCH_RP_IDX_LAN			0
#define PCH_RP_IDX_WIFI			14
#define CLK_SRC_LAN			11
#define CLK_SRC_WIFI			13

/* All 9 PCIe clock sources wired on the MS-7D98 PCB (see devicetree.cb) */
static const uint8_t free_running_clk_src[] = { 0, 8, 9, 10, 11, 12, 13, 14, 15 };

static const struct mb_cfg ddr5_mem_config = {
	.type = MEM_TYPE_DDR5,
	.ect = true, /* Early Command Training */
	.UserBd = BOARD_TYPE_DESKTOP_2DPC,
	.LpDdrDqDqsReTraining = 1,
	.ddr_config = {
		.dq_pins_interleaved = true,
	},
};

/*
 * DDR5 SPD5118 hubs on PCH SMBus:
 *   Channel 0 (DIMMA1/DIMMA2): 0x50 / 0x51 (live populated A2 at 0x51)
 *   Channel 1 (DIMMB1/DIMMB2): 0x52 / 0x53 (live populated B2 at 0x53)
 */
bool mainboard_dimm_slot_exists(uint8_t ctrlr, uint8_t channel, uint8_t dimm)
{
	return ctrlr < 2 && channel == 0 && dimm < 2;
}

static const struct mem_spd spd_info = {
	.topo = MEM_TOPO_DIMM_MODULE,
	.smbus = {
		[0] = {
			.addr_dimm[0] = 0x50,
			.addr_dimm[1] = 0x51,
		},
		[1] = {
			.addr_dimm[0] = 0x52,
			.addr_dimm[1] = 0x53,
		},
	},
};

static void disable_pcie_clock_requests(FSP_M_CONFIG *m_cfg)
{
	memset(m_cfg->PcieClkSrcUsage, FSP_CLK_NOTUSED, sizeof(m_cfg->PcieClkSrcUsage));
	memset(m_cfg->PcieClkSrcClkReq, FSP_CLK_NOTUSED, sizeof(m_cfg->PcieClkSrcClkReq));

	for (size_t i = 0; i < ARRAY_SIZE(free_running_clk_src); i++)
		m_cfg->PcieClkSrcUsage[free_running_clk_src[i]] = FSP_CLK_FREE_RUNNING;

	for (size_t i = 0; i < ARRAY_SIZE(m_cfg->CpuPcieRpClockReqMsgEnable); i++)
		m_cfg->CpuPcieRpClockReqMsgEnable[i] = 0;
}

/*
 * On the DDR5 MS-7D98 PCB, Realtek RTL8125BG 2.5GbE PERST# is wired to GPP_B3
 * and M.2 Realtek RTL8852CE Wi-Fi PERST# is wired to GPP_B19 (both in the PWROK
 * reset domain rather than PLTRST#). Replicate stock MSI ProjectConfig_PEIEarly
 * (0xe06d0730 / 0xe06d0830: 1 -> 0 -> >=30 ms -> 1) followed by a 50 ms post-reset
 * stabilization window so both chips complete internal eFuse autoload and activate
 * PCIe SerDes terminations before FspMemoryInit trains PCH RP1 and RP15.
 */
static void reset_onboard_pcie_devices(FSP_M_CONFIG *m_cfg)
{
	const bool lan_en = get_uint_option("onboard_lan", 1) != 0;
	const bool wifi_en = ms7d98_wifi_pcie_enabled(get_uint_option("onboard_wifi", 1));

	gpio_output(GPP_B3, 1);
	gpio_output(GPP_B19, 1);
	gpio_output(GPP_B3, 0);
	gpio_output(GPP_B19, 0);
	mdelay(35);

	if (lan_en) {
		gpio_output(GPP_B3, 1);
	} else {
		printk(BIOS_INFO, "LAN: Onboard RTL8125 disabled in Setup (holding GPP_B3 PERST# low)\n");
		m_cfg->PcieRpEnableMask &= ~BIT(PCH_RP_IDX_LAN);
		m_cfg->PcieClkSrcUsage[CLK_SRC_LAN] = FSP_CLK_NOTUSED;
	}

	if (wifi_en) {
		gpio_output(GPP_B19, 1);
	} else {
		printk(BIOS_INFO, "WIFI: Onboard RTL8852CE disabled in Setup (holding GPP_B19 PERST# low)\n");
		m_cfg->PcieRpEnableMask &= ~BIT(PCH_RP_IDX_WIFI);
		m_cfg->PcieClkSrcUsage[CLK_SRC_WIFI] = FSP_CLK_NOTUSED;
	}

	if (lan_en || wifi_en)
		mdelay(50);
}

static void apply_premem_cpu_and_vr_options(FSP_M_CONFIG *m_cfg, bool in_recovery)
{

	/* Intel VMX (VT-x) hardware virtualization */
	m_cfg->VmxEnable = get_uint_option("cpu_vmx", 1) ? 1 : 0;

	/*
	 * DDR5 SPD5118 hubs require SMBus page-select writes to MR11 (0x0B) on
	 * 0x50..0x53 for Linux spd5118 hwmon DIMM temperature sensors to bind
	 * (non-volatile SPD EEPROM blocks remain write-protected inside SPD5118).
	 * Match stock MSI E7D98IMS.C70 default (0) unless locked in Security Setup.
	 */
	m_cfg->SmbusSpdWriteDisable = get_uint_option("spd_write_disable", 0) ? 1 : 0;

	if (!get_uint_option("cpu_cstates", 1))
		m_cfg->EnableC6Dram = 0;

	/* Ring Down-Bin & Thermal Velocity Boost (TVB) policy */
	m_cfg->RingDownBin = get_uint_option("ring_down_bin", 1) ? 1 : 0;
	m_cfg->TvbRatioClipping = get_uint_option("tvb_ratio_clipping", 0) ? 1 : 0;
	m_cfg->TvbVoltageOptimization = get_uint_option("tvb_voltage_opt", 1) ? 1 : 0;

	if (in_recovery) {
		printk(BIOS_WARNING,
		       "CPU/VR: CMOS recovery active, bypassing pre-mem core/CEP/offset overrides\n");
		return;
	}

	const uint8_t p_cores =
		ms7d98_clamp_active_p_cores(get_uint_option("active_p_cores", 0), false);
	if (p_cores != 0xffU) {
		m_cfg->ActiveCoreCount = p_cores;
		printk(BIOS_INFO, "CPU: Limiting active P-cores to %u\n", p_cores);
	}

	const uint8_t e_cores =
		ms7d98_clamp_active_e_cores(get_uint_option("active_e_cores", 0xff), false);
	if (e_cores != 0xffU) {
		m_cfg->ActiveSmallCoreCount = e_cores;
		printk(BIOS_INFO, "CPU: Limiting active E-cores to %u\n", e_cores);
	}

	/* AVX2 negative ratio down-bin offset (1..15 bins below active P-core ratio) */
	const unsigned int avx2_off = get_uint_option("avx2_ratio_offset", 0);
	if (avx2_off >= 1 && avx2_off <= 15) {
		m_cfg->OcSupport = 1;
		m_cfg->Avx2RatioOffset = (uint8_t)avx2_off;
		printk(BIOS_INFO, "CPU: Requested AVX2 negative ratio offset -%ux\n", avx2_off);
	}

	/*
	 * On unlocked / partially-unlocked CPUs (MSR_FLEX_RATIO[19:17] OC_BINS > 0),
	 * raise pre-mem OC mailbox ratio ceilings when requested in Setup.
	 * Ratio capping below fused max is applied post-mem in FSP-S TurboRatioLimit*.
	 */
	const uint8_t oc_bins = (uint8_t)((rdmsr(MSR_FLEX_RATIO).lo >> 17) & 0x07U);
	if (oc_bins > 0) {
		const unsigned int p_max = get_uint_option("pcore_max_ratio", 0);
		const uint8_t fused_p1c = (uint8_t)(rdmsr(MSR_TURBO_RATIO_LIMIT).lo & 0xffU);
		if (p_max >= 30 && p_max <= 62 && p_max > fused_p1c) {
			m_cfg->OcSupport = 1;
			m_cfg->CoreMaxOcRatio = (uint8_t)p_max;
			m_cfg->PerCoreRatioOverride = 1;
			for (size_t i = 0; i < ARRAY_SIZE(m_cfg->PerCoreRatio); i++)
				m_cfg->PerCoreRatio[i] = (uint8_t)p_max;
			printk(BIOS_INFO, "CPU: Unlocked P-Core OC Max Ratio -> %ux\n", p_max);
		}

		const unsigned int e_max = get_uint_option("ecore_max_ratio", 0);
		if (e_cores != 0 && e_max >= 24 && e_max <= 48) {
			m_cfg->OcSupport = 1;
			for (size_t i = 0; i < ARRAY_SIZE(m_cfg->AtomClusterRatio); i++)
				m_cfg->AtomClusterRatio[i] = (uint8_t)e_max;
			printk(BIOS_INFO, "CPU: Unlocked E-Core Cluster Ratio -> %ux\n", e_max);
		}
	}

	/* IA CEP: 0 = Auto (Intel Default), 1 = Enabled, 2 = Disabled */
	const unsigned int ia_cep = get_uint_option("cpu_ia_cep", 0);
	if (ia_cep == 1 || ia_cep == 2) {
		m_cfg->IaCepEnable = (ia_cep == 1) ? 1 : 0;
		printk(BIOS_INFO, "VR: IA Current Excursion Protection (CEP) = %u\n",
		       m_cfg->IaCepEnable);
	}

	if (!get_uint_option("cpu_uvp", 1)) {
		m_cfg->UnderVoltProtection = 0;
		printk(BIOS_INFO, "VR: UnderVolt Protection disabled in Setup\n");
	}

	/*
	 * CPU Core Voltage Offset:
	 *   0 = Auto (0 mV)
	 *   1..6 = -25, -50, -75, -100, -125, -150 mV
	 *   7..8 = +25, +50 mV
	 */
	const unsigned int voff_sel = get_uint_option("cpu_vcore_offset", 0);
	if (voff_sel >= 1 && voff_sel <= 8) {
		const bool neg = (voff_sel <= 6);
		const uint16_t mv = neg ? (uint16_t)(voff_sel * 25U) :
					  (uint16_t)((voff_sel - 6U) * 25U);
		m_cfg->OcSupport = 1;
		m_cfg->CoreVfConfigScope = 1;
		if (neg)
			m_cfg->UnderVoltProtection = 0;
		for (size_t i = 0; i < ARRAY_SIZE(m_cfg->PerCoreVoltageOffset); i++) {
			m_cfg->PerCoreVoltageOffset[i] = mv;
			m_cfg->PerCoreVoltageOffsetPrefix[i] = neg ? 1 : 0;
		}
		for (size_t i = 0; i < ARRAY_SIZE(m_cfg->PerAtomClusterVoltageOffset); i++) {
			m_cfg->PerAtomClusterVoltageOffset[i] = mv;
			m_cfg->PerAtomClusterVoltageOffsetPrefix[i] = neg ? 1 : 0;
		}
		printk(BIOS_INFO, "VR: Requested CPU Core/Atom VF offset %c%u mV\n",
		       neg ? '-' : '+', mv);
	}
}

void mainboard_memory_init_params(FSPM_UPD *mupd)
{
	/* Match stock MSI DMI Gen4 speed and disable DMI ASPM; scan external PCIe graphics */
	mupd->FspmConfig.DmiMaxLinkSpeed = 4;
	mupd->FspmConfig.DmiAspm = 0;
	mupd->FspmConfig.DmiAspmCtrl = 0;
	mupd->FspmConfig.SkipExtGfxScan = 0;
	mupd->FspmConfig.GpioOverride = 0;

	/* Configure all 282 DDR5 board GPIOs prior to FSP-M, keeping DRAM_LED lit */
	gpio_configure_pads(gpio_table, ARRAY_SIZE(gpio_table));
	gpio_configure_pads(early_gpio_table, ARRAY_SIZE(early_gpio_table));
	if (!get_uint_option("ez_debug_leds", 1))
		gpio_output(GPP_H22, 1);

	/* Keep all active PCIe reference clocks free-running matching stock MSI C.70 */
	disable_pcie_clock_requests(&mupd->FspmConfig);

	/* Pulse active-low PERST# on onboard RTL8125 LAN (GPP_B3) & RTL8852CE Wi-Fi (GPP_B19) */
	reset_onboard_pcie_devices(&mupd->FspmConfig);

	/*
	 * PCI_E1 (00:01.0, CPU RP2, UPD index 1) is rated for PCIe 4.0 (16 GT/s)
	 * by MSI, while Raptor Lake silicon + RTX 5070 support Gen5 (32 GT/s).
	 * Default to Gen4 (4) matching stock BIOS; allow opt-in Gen5 with automatic
	 * CMOS boot & link-degradation fallback (peg_speed.c).
	 */
	const bool s3wake = mupd->FspmArchUpd.BootMode == FSP_BOOT_ON_S3_RESUME;
	const bool want_gen5 = get_uint_option("peg_gen5", 0) &&
			       mupd->FspmConfig.CpuPcieRpPcieSpeed[1] == 0;
	bool peg_failed = false;

	if (!peg_gen5_begin(want_gen5, s3wake, &peg_failed)) {
		if (mupd->FspmConfig.CpuPcieRpPcieSpeed[1] == 0)
			mupd->FspmConfig.CpuPcieRpPcieSpeed[1] = 4;
		if (want_gen5)
			printk(BIOS_WARNING, "PEG: Gen5 failed before, using Gen4\n");
	} else {
		printk(BIOS_INFO, "PEG: PCI_E1 may train up to Gen5\n");
	}

	if (peg_failed) {
		printk(BIOS_WARNING, "PEG: last boot with Gen5 didn't finish\n");
		mem_recovery_forgive();
	}

	/* Optional M2_1 (CPU 00:06.0, CpuPcieRpPcieSpeed[0]) max link speed override */
	const uint8_t m2_1_speed =
		ms7d98_clamp_pcie_gen_speed(get_uint_option("m2_1_speed", 0));
	if (m2_1_speed > 0) {
		mupd->FspmConfig.CpuPcieRpPcieSpeed[0] = m2_1_speed;
		printk(BIOS_INFO, "PCIE: Capping M2_1 CPU NVMe slot at Gen%u\n", m2_1_speed);
	}

	memcfg_init(mupd, &ddr5_mem_config, &spd_info, false);
	/* mem_options_apply updates the unified CMOS watchdog state for RAM & CPU/VR OC */
	const enum mem_level mem_lvl = mem_options_apply(mupd);
	apply_premem_cpu_and_vr_options(&mupd->FspmConfig, mem_lvl != MEM_LEVEL_USER);
}
