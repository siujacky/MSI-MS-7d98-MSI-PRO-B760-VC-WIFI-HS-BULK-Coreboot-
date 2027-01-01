/* SPDX-License-Identifier: GPL-2.0-only */

#include <acpi/acpi.h>
#include <arch/io.h>
#include <bootstate.h>
#include <cf9_reset.h>
#include <console/console.h>
#include <cpu/x86/mp.h>
#include <cpu/x86/msr.h>
#include <delay.h>
#include <device/device.h>
#include <device/mmio.h>
#include <device/pci.h>
#include <device/pci_ops.h>
#include <device/pnp.h>
#include <device/smbus_host.h>
#include <drivers/crb/tpm.h>
#include <gpio.h>
#include <intelblocks/cpulib.h>
#include <intelblocks/cse.h>
#include <intelblocks/msr.h>
#include <intelblocks/pmclib.h>
#include <intelblocks/tco.h>
#include <option.h>
#include <pc80/i8254.h>
#include <pc80/mc146818rtc.h>
#include <security/tpm/tspi.h>
#include <smbios.h>
#include <soc/pci_devs.h>
#include <soc/pm.h>
#include <soc/ramstage.h>
#include <soc/smbus.h>
#include <soc/soc_chip.h>
#include <soc/vr_config.h>
#include <stdio.h>
#include <string.h>
#include <superio/nuvoton/nct6687d/chip.h>
#include <superio/nuvoton/nct6687d/nct6687d.h>
#include "gpio.h"
#include "hwmon_explorer.h"
#include "mem_recovery.h"
#include "oem_features.h"
#include "peg_speed.h"

#define SIO_PORT 0x4e
#define MS7D98_NUM_FAN_HEADERS 7

#ifndef MSR_MISC_FEATURE_CONTROL
#define MSR_MISC_FEATURE_CONTROL		0x1a4
#endif
#ifndef MSR_TURBO_RATIO_LIMIT_CORES
#define MSR_TURBO_RATIO_LIMIT_CORES		0x1ae
#endif
#ifndef MSR_ATOM_TURBO_RATIO_LIMIT
#define MSR_ATOM_TURBO_RATIO_LIMIT		0x650
#endif
#ifndef MSR_ATOM_TURBO_RATIO_LIMIT_CORES
#define MSR_ATOM_TURBO_RATIO_LIMIT_CORES	0x651
#endif

/* Upper CMOS 4-byte guard (0xec..0xef) for 1-shot Intel PTT CSME transitions */
#define PTT_CMOS_BASE  0xec
#define PTT_CMOS_MAGIC 0x97

struct ptt_cmos_state {
	uint8_t magic;
	uint8_t attempted;
	uint8_t reserved;
	uint8_t checksum;
} __packed;

_Static_assert(PTT_CMOS_BASE + sizeof(struct ptt_cmos_state) <= 0xf0,
	       "CMOS ptt_cmos_state overlaps mem_state");

static uint8_t ptt_cmos_checksum(const struct ptt_cmos_state *st)
{
	return (uint8_t)(0x6dU ^ st->magic ^ (uint8_t)(st->attempted * 13U) ^ st->reserved);
}

static uint8_t ptt_cmos_load_attempted(void)
{
	struct ptt_cmos_state st;
	uint8_t *p = (uint8_t *)&st;

	for (size_t i = 0; i < sizeof(st); i++)
		p[i] = cmos_read(PTT_CMOS_BASE + i);

	if (st.magic == PTT_CMOS_MAGIC && st.checksum == ptt_cmos_checksum(&st))
		return st.attempted;
	return 0U;
}

static void ptt_cmos_store_attempted(uint8_t attempted)
{
	struct ptt_cmos_state st = {
		.magic = PTT_CMOS_MAGIC,
		.attempted = attempted,
		.reserved = 0,
	};
	st.checksum = ptt_cmos_checksum(&st);
	const uint8_t *p = (const uint8_t *)&st;

	for (size_t i = 0; i < sizeof(st); i++) {
		if (cmos_read(PTT_CMOS_BASE + i) != p[i])
			cmos_write(p[i], PTT_CMOS_BASE + i);
	}
}

unsigned int pci_max_resizable_bar_bits(const struct device *dev)
{
#if CONFIG(PCIEXP_SUPPORT_RESIZABLE_BARS)
	const unsigned int mode = get_uint_option("rebar_mode", MS7D98_REBAR_AUTO_32G);
	return ms7d98_resolve_rebar_bits(mode, CONFIG_PCIEXP_DEFAULT_MAX_RESIZABLE_BAR_BITS);
#else
	return 0;
#endif
}

bool platform_tpm_enabled(void)
{
	const unsigned int tpm_mode = get_uint_option("tpm_mode", MS7D98_TPM_INTEL_PTT);

	if (tpm_mode == MS7D98_TPM_DISABLED)
		return false;

	if (tpm_mode == MS7D98_TPM_INTEL_PTT)
		return crb_tpm_is_active();

	/* MS7D98_TPM_DTPM_JTPM1: check TIS DID_VID at 0xfed40f00 before probing */
	return read32p(CONFIG_TPM_TIS_BASE_ADDRESS + 0x0f00U) != 0xffffffffU;
}

static struct superio_nuvoton_nct6687d_config custom_hwm_conf;

void mainboard_fill_fadt(acpi_fadt_t *fadt)
{
	fadt->preferred_pm_profile = PM_DESKTOP;
	fadt->iapc_boot_arch |= ACPI_FADT_LEGACY_DEVICES | ACPI_FADT_8042;
}

static bool ez_leds_enabled(void)
{
	return get_uint_option("ez_debug_leds", 1) != 0;
}

static struct device *find_sio_ldn(uint16_t port, uint16_t ldn)
{
	struct device *dev = NULL;

	while ((dev = dev_find_path(dev, DEVICE_PATH_PNP)) != NULL) {
		if (dev->path.pnp.port == port && dev->path.pnp.device == ldn)
			return dev;
	}
	return NULL;
}

static void apply_fan_profile_override(void)
{
	const unsigned int fan_profile = get_uint_option("fan_profile", MS7D98_FAN_DEFAULT);
	unsigned int step_time = get_uint_option("fan_step_time", 1);

	if (step_time < 1)
		step_time = 1;
	else if (step_time > 10)
		step_time = 10;

	if (fan_profile == MS7D98_FAN_DEFAULT && step_time == 1)
		return;

	struct device *ec_dev = find_sio_ldn(SIO_PORT, NCT6687D_EC);
	if (!ec_dev || !ec_dev->chip_info)
		return;

	struct ms7d98_custom_fan_points custom_pts = {
		.temp_c = {
			get_uint_option("fan_p1_temp", 40),
			get_uint_option("fan_p2_temp", 55),
			get_uint_option("fan_p3_temp", 70),
			get_uint_option("fan_p4_temp", 85),
		},
		.pwm_pct = {
			get_uint_option("fan_p1_pwm", 25),
			get_uint_option("fan_p2_pwm", 45),
			get_uint_option("fan_p3_pwm", 70),
			get_uint_option("fan_p4_pwm", 100),
		},
		.pump_pwm_pct = get_uint_option("pump_custom_pwm", 100),
	};

	custom_hwm_conf = *(const struct superio_nuvoton_nct6687d_config *)ec_dev->chip_info;
	for (size_t i = 0; i < MS7D98_NUM_FAN_HEADERS; i++) {
		const bool is_pump = (i == 1); /* FAN2 = PUMP_FAN1 */
		if (fan_profile == MS7D98_FAN_CUSTOM) {
			ms7d98_build_custom_fan_curve(&custom_pts, is_pump,
						      custom_hwm_conf.fans[i].smart_fan.temp_levels,
						      custom_hwm_conf.fans[i].smart_fan.speed_levels);
		} else if (fan_profile != MS7D98_FAN_DEFAULT) {
			ms7d98_get_fan_curve(fan_profile, is_pump,
					     custom_hwm_conf.fans[i].smart_fan.temp_levels,
					     custom_hwm_conf.fans[i].smart_fan.speed_levels);
		}
		custom_hwm_conf.fans[i].smart_fan.step_up_time = (uint8_t)step_time;
		custom_hwm_conf.fans[i].smart_fan.step_down_time = (uint8_t)step_time;
	}
	ec_dev->chip_info = &custom_hwm_conf;
	printk(BIOS_INFO, "HWM: Applied NCT6687D Smart Fan IV profile %u (step %u) across 7 headers\n",
	       fan_profile, step_time);
}

static void disable_root_devfn(unsigned int devfn, const char *label)
{
	struct device *dev = pcidev_path_on_root(devfn);

	if (dev && dev->enabled) {
		printk(BIOS_INFO, "MS-7D98: disabling %s\n", label);
		dev->enabled = 0;
	}
}

/*
 * Verify post-FSP-M link status on onboard Realtek PCIe endpoints whose PERST#
 * comes from PCH GPIOs (GPP_B3 -> RTL8125 2.5GbE on RP1; GPP_B19 -> RTL8852CE
 * Wi-Fi on RP15). If a root port is visible in PCI config space before FSP-S
 * yet DLLLA is not active, pulse PERST# and request link retrain so FSP-S does
 * not hide the port.
 */
static void ensure_onboard_pcie_rp_link(unsigned int devfn, gpio_t perst_pad, const char *name)
{
	struct device *rp = pcidev_path_on_root(devfn);
	size_t cap;

	if (!rp || !rp->enabled || pci_read_config16(rp, PCI_VENDOR_ID) == 0xffff)
		return;

	cap = pci_find_capability(rp, PCI_CAP_ID_PCIE);
	if (!cap)
		return;

	if (pci_read_config16(rp, cap + PCI_EXP_LNKSTA) & PCI_EXP_LNKSTA_DLLLA)
		return;

	printk(BIOS_INFO, "%s: link not yet active after FSP-M, pulsing PERST# and retraining\n",
	       name);
	gpio_output(perst_pad, 0);
	mdelay(35);
	gpio_output(perst_pad, 1);
	mdelay(50);

	uint16_t lnkctl = pci_read_config16(rp, cap + PCI_EXP_LNKCTL);
	lnkctl &= ~PCI_EXP_LNKCTL_LD;
	pci_write_config16(rp, cap + PCI_EXP_LNKCTL, lnkctl | PCI_EXP_LNKCTL_RL);
	mdelay(20);
}

static void init_mainboard(void *chip_info)
{
	struct device *igd = pcidev_path_on_root(SA_DEVFN_IGD);
	struct device *vmd = pcidev_path_on_root(SA_DEVFN_VMD);
	const bool lan_en = get_uint_option("onboard_lan", 1) != 0;
	const unsigned int wifi_mode = get_uint_option("onboard_wifi", 1);
	const bool wifi_pcie_en = ms7d98_wifi_pcie_enabled(wifi_mode);
	const bool audio_en = get_uint_option("onboard_audio", 1) != 0;
	const bool sata_en = get_uint_option("sata_controller", 1) != 0;
	const bool vmd_en = get_uint_option("vmd_enable", 0) != 0;
	const bool lpt_en = get_uint_option("parallel_port", 1) != 0;

	gpio_configure_pads(gpio_table, ARRAY_SIZE(gpio_table));

	/*
	 * 4-LED hardware progress milestone #1 (Early ramstage: HSPHY, FSP-S, PCI BARs):
	 * DRAM_LED# (GPP_H22) is now OFF; turn VGA_LED# (GPP_H23, 3rd LED, active low) ON
	 * unless EZ Debug LEDs were disabled in Setup.
	 */
	gpio_output(GPP_H23, ez_leds_enabled() ? 0 : 1);

	if (lan_en) {
		ensure_onboard_pcie_rp_link(PCH_DEVFN_PCIE1, GPP_B3, "LAN (RTL8125 RP1)");
	} else {
		gpio_output(GPP_B3, 0);
		disable_root_devfn(PCH_DEVFN_PCIE1, "Onboard RTL8125 2.5GbE (disabled in Setup)");
	}

	if (wifi_pcie_en) {
		ensure_onboard_pcie_rp_link(PCH_DEVFN_PCIE15, GPP_B19, "WIFI (RTL8852CE RP15)");
	} else {
		gpio_output(GPP_B19, 0);
		disable_root_devfn(PCH_DEVFN_PCIE15, "Onboard RTL8852CE Wi-Fi (disabled in Setup)");
	}

	if (!sata_en)
		disable_root_devfn(PCH_DEVFN_SATA, "Onboard SATA AHCI controller (disabled in Setup)");

	if (vmd) {
		vmd->enabled = vmd_en ? 1 : 0;
		if (vmd_en)
			printk(BIOS_INFO, "VMD: Enabling Intel VMD RAID controller (00:0e.0)\n");
	}

	if (!audio_en)
		disable_root_devfn(PCH_DEVFN_HDA, "PCH HD Audio (ALC897)");

	if (!lpt_en) {
		struct device *lpt = find_sio_ldn(SIO_PORT, NCT6687D_PP);
		if (lpt) {
			printk(BIOS_INFO, "SIO: Disabling Parallel Port JLPT1 (PNP 4e.1)\n");
			lpt->enabled = 0;
		}
	}

	apply_fan_profile_override();

	/*
	 * Disable devicetree igpu node early (before soc_init_pre_device -> FspSiliconInit)
	 * on -F SKU CPUs (e.g. i7-14700F) where 00:02.0 is fused off in hardware, preventing
	 * FSP-S from attempting PeiGraphicsPeimInit GOP on a non-existent iGPU.
	 */
	if (igd && pci_read_config16(igd, PCI_VENDOR_ID) == 0xffff) {
		printk(BIOS_INFO, "IGD: 00:02.0 not present (-F SKU CPU), disabling igpu node\n");
		igd->enabled = 0;
	}
}

/*
 * 4-LED hardware progress milestone #2 (Late ramstage: HDA, SMM, TPM, ACPI, CSME EOP):
 * FSP-S and PCI resource allocation succeeded -> turn VGA_LED# OFF and BOOT_LED# (4th LED) ON.
 */
static void late_ramstage_led(void *unused)
{
	const bool s3_wake = acpi_is_wakeup_s3();

	gpio_output(GPP_H23, 1);
	gpio_output(GPP_H20, (!s3_wake && ez_leds_enabled()) ? 0 : 1);

	/*
	 * Synchronize Intel PTT (CSME fTPM 2.0) state before init_tpm_dev runs at
	 * BS_DEV_INIT BS_ON_EXIT. When CRB hardware already matches tpm_mode, no
	 * HECI command is sent (0 ms boot impact). do_global_reset() marks a
	 * planned reset for the RAM/PEG watchdogs only if CSME accepts the change.
	 */
	const unsigned int tpm_mode =
		get_uint_option("tpm_mode", MS7D98_TPM_INTEL_PTT);
	const bool ptt_active = crb_tpm_is_active();
	const uint8_t prev_attempted = ptt_cmos_load_attempted();
	bool want_ptt = false;
	uint8_t next_attempted = 0;

	const bool do_toggle = ms7d98_should_toggle_ptt(
		tpm_mode, ptt_active, s3_wake,
		prev_attempted, &want_ptt, &next_attempted);

	if (next_attempted != prev_attempted)
		ptt_cmos_store_attempted(next_attempted);

	if (do_toggle) {
		printk(BIOS_INFO, "TPM: Requesting CSME Intel PTT -> %s\n",
		       want_ptt ? "ENABLED" : "DISABLED");
		cse_enable_ptt(want_ptt);
	}
}

BOOT_STATE_INIT_ENTRY(BS_DEV_INIT, BS_ON_ENTRY, late_ramstage_led, NULL);

/*
 * Native PCH SMBus (00:1f.4, BAR4 0xefa0) ENE DRAM RGB discovery & boot-time init
 * for G.Skill Trident Z / Trident Z5 DDR5 RGB and compatible ENE 6K5830 / Aura
 * DRAM modules (0x70..0x77). Runs at BS_POST_DEVICE after pch_smbus_init() and
 * before BS_WRITE_TABLES builds the CFR setup menu so Board Explorer & Mystic Light
 * display live detected SMBus RGB DIMM topology.
 */
struct ms7d98_ene_dram_mod {
	uint8_t addr;
	uint8_t led_count;
	uint16_t effect_reg;
	char version[16];
};

static char g_dram_rgb_status[128] =
	"DRAM RGB (SMBus): No SMBus RGB DIMMs Detected";

void ms7d98_explorer_dram_rgb_cb(struct sm_object *new)
{
	new->sm_comment.ui_name = g_dram_rgb_status;
}

uint16_t ms7d98_get_smbus_io_base(void)
{
	struct device *smbus = pcidev_path_on_root(PCH_DEVFN_SMBUS);
	if (!smbus || pci_read_config16(smbus, PCI_VENDOR_ID) == 0xffff)
		return 0;

	const uint16_t cmd = pci_read_config16(smbus, PCI_COMMAND);
	if (!(cmd & PCI_COMMAND_IO))
		return 0;

	const uint32_t bar4 = pci_read_config32(smbus, PCI_BASE_ADDRESS_4);
	return (uint16_t)(bar4 & 0xffe0U);
}

static int ms7d98_ene_reg_read(uint16_t smbus_base, uint8_t addr, uint16_t reg)
{
	if (do_smbus_write_word(smbus_base, addr, 0x00, ms7d98_ene_bswap16(reg)) < 0)
		return -1;
	return do_smbus_read_byte(smbus_base, addr, 0x81);
}

static int ms7d98_ene_reg_write(uint16_t smbus_base, uint8_t addr, uint16_t reg, uint8_t val)
{
	if (do_smbus_write_word(smbus_base, addr, 0x00, ms7d98_ene_bswap16(reg)) < 0)
		return -1;
	return do_smbus_write_byte(smbus_base, addr, 0x01, val);
}

static bool ms7d98_ene_read_sig_a0(uint16_t smbus_base, uint8_t addr, uint8_t sig16[16])
{
	for (uint8_t i = 0; i < 16U; i++) {
		const int v = do_smbus_read_byte(smbus_base, addr, (uint8_t)(0xa0U + i));
		if (v < 0)
			return false;
		sig16[i] = (uint8_t)v;
		if (sig16[i] != i)
			return false;
	}
	return true;
}

static void ms7d98_ene_remap_unmapped_0x77(uint16_t smbus_base)
{
	uint8_t sig[16];
	uint8_t target = MS7D98_ENE_DRAM_ADDR_MIN;

	for (uint8_t slot = 0; slot < MS7D98_ENE_DRAM_MAX_SLOTS; slot++) {
		if (!ms7d98_ene_read_sig_a0(smbus_base, MS7D98_ENE_DRAM_UNMAPPED_ADDR, sig))
			break;

		while (target < MS7D98_ENE_DRAM_UNMAPPED_ADDR &&
		       do_smbus_read_byte(smbus_base, target, 0xa0U) >= 0)
			target++;

		if (target >= MS7D98_ENE_DRAM_UNMAPPED_ADDR)
			break;

		printk(BIOS_INFO, "DRAM RGB: Remapping ENE slot %u from 0x77 -> 0x%02x\n",
		       slot, target);
		if (ms7d98_ene_reg_write(smbus_base, MS7D98_ENE_DRAM_UNMAPPED_ADDR,
					 MS7D98_ENE_REG_SLOT_INDEX, slot) < 0 ||
		    ms7d98_ene_reg_write(smbus_base, MS7D98_ENE_DRAM_UNMAPPED_ADDR,
					 MS7D98_ENE_REG_I2C_ADDRESS, (uint8_t)(target << 1)) < 0)
			break;
		target++;
	}
}

static void ms7d98_apply_ene_dram_mod(uint16_t smbus_base,
				      const struct ms7d98_ene_dram_mod *mod,
				      const struct ms7d98_ene_dram_plan *plan)
{
	const int cur_direct = ms7d98_ene_reg_read(smbus_base, mod->addr, MS7D98_ENE_REG_DIRECT);
	const int cur_mode = ms7d98_ene_reg_read(smbus_base, mod->addr, MS7D98_ENE_REG_MODE);
	const int cur_speed = ms7d98_ene_reg_read(smbus_base, mod->addr, MS7D98_ENE_REG_SPEED);
	const int cur_dir = ms7d98_ene_reg_read(smbus_base, mod->addr, MS7D98_ENE_REG_DIRECTION);

	bool same = (cur_direct == 0 &&
		     cur_mode == (int)plan->ene_mode &&
		     cur_speed == (int)plan->ene_speed &&
		     cur_dir == (int)plan->ene_direction);

	if (same && plan->write_colors) {
		const int r0 = ms7d98_ene_reg_read(smbus_base, mod->addr, mod->effect_reg + 0U);
		const int b0 = ms7d98_ene_reg_read(smbus_base, mod->addr, mod->effect_reg + 1U);
		const int g0 = ms7d98_ene_reg_read(smbus_base, mod->addr, mod->effect_reg + 2U);
		const uint16_t last = (uint16_t)(mod->effect_reg + 3U * (mod->led_count - 1U));
		const int rl = ms7d98_ene_reg_read(smbus_base, mod->addr, last + 0U);
		const int bl = ms7d98_ene_reg_read(smbus_base, mod->addr, last + 1U);
		const int gl = ms7d98_ene_reg_read(smbus_base, mod->addr, last + 2U);
		same = (r0 == (int)plan->r && b0 == (int)plan->b && g0 == (int)plan->g &&
			rl == (int)plan->r && bl == (int)plan->b && gl == (int)plan->g);
	}

	if (same)
		return;

	if (plan->write_colors) {
		for (uint8_t led = 0; led < mod->led_count; led++) {
			const uint16_t base_reg = (uint16_t)(mod->effect_reg + 3U * led);
			ms7d98_ene_reg_write(smbus_base, mod->addr, base_reg + 0U, plan->r);
			ms7d98_ene_reg_write(smbus_base, mod->addr, base_reg + 1U, plan->b);
			ms7d98_ene_reg_write(smbus_base, mod->addr, base_reg + 2U, plan->g);
		}
	}

	ms7d98_ene_reg_write(smbus_base, mod->addr, MS7D98_ENE_REG_MODE, plan->ene_mode);
	ms7d98_ene_reg_write(smbus_base, mod->addr, MS7D98_ENE_REG_SPEED, plan->ene_speed);
	ms7d98_ene_reg_write(smbus_base, mod->addr, MS7D98_ENE_REG_DIRECTION, plan->ene_direction);
	ms7d98_ene_reg_write(smbus_base, mod->addr, MS7D98_ENE_REG_DIRECT, 0x00U);
	ms7d98_ene_reg_write(smbus_base, mod->addr, MS7D98_ENE_REG_APPLY, MS7D98_ENE_APPLY_VAL);
}

static void ms7d98_init_dram_rgb(void *unused)
{
	const uint16_t smbus_base = ms7d98_get_smbus_io_base();
	if (!smbus_base)
		return;

	ms7d98_ene_remap_unmapped_0x77(smbus_base);

	struct ms7d98_ene_dram_mod mods[8];
	size_t mod_cnt = 0;

	for (uint8_t addr = MS7D98_ENE_DRAM_ADDR_MIN;
	     addr <= MS7D98_ENE_DRAM_ADDR_MAX && mod_cnt < ARRAY_SIZE(mods); addr++) {
		uint8_t sig[16];
		char micron[16];
		char dev_name[16];

		if (!ms7d98_ene_read_sig_a0(smbus_base, addr, sig))
			continue;

		bool read_ok = true;
		for (uint8_t i = 0; i < 16U; i++) {
			const int m = ms7d98_ene_reg_read(
				smbus_base, addr, (uint16_t)(MS7D98_ENE_REG_MICRON_CHECK + i));
			const int n = ms7d98_ene_reg_read(
				smbus_base, addr, (uint16_t)(MS7D98_ENE_REG_DEVICE_NAME + i));
			if (m < 0 || n < 0) {
				read_ok = false;
				break;
			}
			micron[i] = (char)m;
			dev_name[i] = (char)n;
		}
		if (!read_ok)
			continue;
		dev_name[15] = '\0';

		const int c2 = ms7d98_ene_reg_read(
			smbus_base, addr, MS7D98_ENE_REG_CONFIG_TABLE + MS7D98_ENE_CFG_LED_COUNT_OFF);
		const int c3 = ms7d98_ene_reg_read(
			smbus_base, addr, MS7D98_ENE_REG_CONFIG_TABLE + MS7D98_ENE_CFG_LED_COUNT_ALT_OFF);
		if (c2 < 0 || c3 < 0)
			continue;

		uint16_t effect_reg = 0;
		uint8_t led_count = 0;
		if (!ms7d98_ene_classify_dram(sig, micron, dev_name,
					      (uint8_t)c2, (uint8_t)c3,
					      &effect_reg, &led_count))
			continue;

		mods[mod_cnt].addr = addr;
		mods[mod_cnt].led_count = led_count;
		mods[mod_cnt].effect_reg = effect_reg;
		memcpy(mods[mod_cnt].version, dev_name, sizeof(mods[mod_cnt].version));
		printk(BIOS_INFO, "DRAM RGB: Detected ENE %s @ SMBus 0x%02x (%s, %u LEDs)\n",
		       mods[mod_cnt].version, addr, ms7d98_dram_rgb_slot_name(addr), led_count);
		mod_cnt++;
	}

	if (mod_cnt == 0)
		return;

	char list_buf[72];
	list_buf[0] = '\0';
	size_t pos = 0;
	for (size_t i = 0; i < mod_cnt && pos + 1 < sizeof(list_buf); i++) {
		const int n = snprintf(list_buf + pos, sizeof(list_buf) - pos,
				       "%s%s@0x%02x(%uL)",
				       (i > 0) ? ", " : "",
				       ms7d98_dram_rgb_slot_name(mods[i].addr),
				       mods[i].addr,
				       mods[i].led_count);
		if (n > 0) {
			const size_t rem = sizeof(list_buf) - pos;
			pos += ((size_t)n < rem) ? (size_t)n : (rem - 1);
		}
	}
	snprintf(g_dram_rgb_status, sizeof(g_dram_rgb_status),
		 "DRAM RGB (SMBus): %zu Module%s [%s] (%s)",
		 mod_cnt, (mod_cnt == 1) ? "" : "s", list_buf, mods[0].version);

	struct ms7d98_mystic_cfg mystic_cfg = {
		.enable = get_uint_option("mystic_light_usb", 1) != 0,
		.ctrl_mode = (uint8_t)get_uint_option("mystic_ctrl_mode", MS7D98_RGB_CTRL_SYNC_ALL),
		.sync = {
			.mode = (uint8_t)get_uint_option("mystic_light_mode", MS7D98_RGB_RAINBOW_WAVE),
			.speed = (uint8_t)get_uint_option("mystic_light_speed", 0),
			.brightness = (uint8_t)get_uint_option("mystic_light_brightness", 10),
			.color_preset = (uint8_t)get_uint_option("mystic_light_color", MS7D98_RGB_COLOR_MSI_RED),
			.r = (uint8_t)get_uint_option("mystic_custom_r", 255),
			.g = (uint8_t)get_uint_option("mystic_custom_g", 0),
			.b = (uint8_t)get_uint_option("mystic_custom_b", 128),
		},
		.jargb1 = {
			.mode = (uint8_t)get_uint_option("mystic_jargb1_mode", MS7D98_RGB_RAINBOW_WAVE),
			.speed = (uint8_t)get_uint_option("mystic_jargb1_speed", 0),
			.brightness = (uint8_t)get_uint_option("mystic_jargb1_brightness", 10),
			.color_preset = (uint8_t)get_uint_option("mystic_jargb1_color", MS7D98_RGB_COLOR_CYBER_CYAN),
			.r = (uint8_t)get_uint_option("mystic_jargb1_r", 0),
			.g = (uint8_t)get_uint_option("mystic_jargb1_g", 255),
			.b = (uint8_t)get_uint_option("mystic_jargb1_b", 255),
		},
	};

	struct ms7d98_dram_rgb_cfg dram_cfg = {
		.ctrl_mode = (uint8_t)get_uint_option("dram_rgb_ctrl", MS7D98_DRAM_RGB_SYNC_MYSTIC),
		.zone = {
			.mode = (uint8_t)get_uint_option("dram_rgb_mode", MS7D98_RGB_RAINBOW_WAVE),
			.speed = (uint8_t)get_uint_option("dram_rgb_speed", 2),
			.brightness = (uint8_t)get_uint_option("dram_rgb_brightness", 10),
			.color_preset = (uint8_t)get_uint_option("dram_rgb_color", MS7D98_RGB_COLOR_CYBER_CYAN),
			.r = (uint8_t)get_uint_option("dram_rgb_r", 0),
			.g = (uint8_t)get_uint_option("dram_rgb_g", 255),
			.b = (uint8_t)get_uint_option("dram_rgb_b", 255),
		},
	};

	struct ms7d98_ene_dram_plan plan;
	if (!ms7d98_build_ene_dram_plan(&mystic_cfg, &dram_cfg, &plan))
		return;

	for (size_t i = 0; i < mod_cnt; i++)
		ms7d98_apply_ene_dram_mod(smbus_base, &mods[i], &plan);

	printk(BIOS_INFO, "DRAM RGB: Configured %zu SMBus DIMM(s) (mode=%u speed=%u)\n",
	       mod_cnt, plan.ene_mode, plan.ene_speed);
}

BOOT_STATE_INIT_ENTRY(BS_POST_DEVICE, BS_ON_ENTRY, ms7d98_init_dram_rgb, NULL);

/*
 * Re-apply OEM MSI 4-register NCT6687D AC Power Loss S0 state after generic
 * nct6687d_init() runs in BS_DEV_INIT (generic superio.c writes 0x40 to LDN 0x0a
 * reg 0xeb for Last State, whereas MSI's hardware power-latch circuit uses 0x60
 * paired with LDN 0x0a 0xe7/0xec and LDN 0x0d 0xf0).
 */
static void restore_oem_sio_power_loss_latch(void *unused)
{
	const unsigned int ac_mode = get_uint_option("power_on_after_fail",
						     CONFIG_MAINBOARD_POWER_FAILURE_STATE);

	outb(0x87, SIO_PORT);
	outb(0x87, SIO_PORT);

	pnp_write_index(SIO_PORT, 0x07, NCT6687D_ACPI);
	const uint8_t eb = pnp_read_index(SIO_PORT, 0xeb);
	const uint8_t e7 = pnp_read_index(SIO_PORT, 0xe7);
	const uint8_t ec = pnp_read_index(SIO_PORT, 0xec);

	pnp_write_index(SIO_PORT, 0x07, NCT6687D_SLEEP_PWR);
	const uint8_t f0 = pnp_read_index(SIO_PORT, 0xf0);

	const struct ms7d98_ac_loss_regs ac =
		ms7d98_calc_ac_loss_regs(ac_mode, false, eb, e7, ec, f0);

	pnp_write_index(SIO_PORT, 0x07, NCT6687D_ACPI);
	pnp_write_index(SIO_PORT, 0xeb, ac.ldn_a_eb);
	pnp_write_index(SIO_PORT, 0xe7, ac.ldn_a_e7);
	pnp_write_index(SIO_PORT, 0xec, ac.ldn_a_ec);

	pnp_write_index(SIO_PORT, 0x07, NCT6687D_SLEEP_PWR);
	pnp_write_index(SIO_PORT, 0xf0, ac.ldn_d_f0);

	outb(0xaa, SIO_PORT);
}

BOOT_STATE_INIT_ENTRY(BS_DEV_INIT, BS_ON_EXIT, restore_oem_sio_power_loss_latch, NULL);

struct ms7d98_prefetch_cfg {
	bool hw_prefetcher;
	bool adj_cache_prefetch;
};

static void program_core_prefetchers(void *arg)
{
	const struct ms7d98_prefetch_cfg *cfg = arg;
	msr_t msr = rdmsr(MSR_MISC_FEATURE_CONTROL);
	const uint32_t new_lo = ms7d98_calc_misc_feature_control_lo(
		msr.lo, cfg->hw_prefetcher, cfg->adj_cache_prefetch);

	if (new_lo != msr.lo) {
		msr.lo = new_lo;
		wrmsr(MSR_MISC_FEATURE_CONTROL, msr);
	}
}

static void configure_cpu_prefetchers_mp(void *unused)
{
	struct ms7d98_prefetch_cfg cfg = {
		.hw_prefetcher = get_uint_option("hw_prefetcher", 1) != 0,
		.adj_cache_prefetch = get_uint_option("adj_cache_prefetch", 1) != 0,
	};

	if (cfg.hw_prefetcher && cfg.adj_cache_prefetch)
		return;

	if (mp_run_on_all_cpus_synchronously(program_core_prefetchers, &cfg) == CB_SUCCESS)
		printk(BIOS_INFO,
		       "CPU: Configured MSR 0x1A4 across all cores (HW Prefetch=%u, AdjLine=%u)\n",
		       cfg.hw_prefetcher, cfg.adj_cache_prefetch);
}

BOOT_STATE_INIT_ENTRY(BS_DEV_INIT, BS_ON_EXIT, configure_cpu_prefetchers_mp, NULL);

static void check_chassis_intrusion(void *unused)
{
	const unsigned int mode = get_uint_option("chassis_intrusion", 0);
	if (mode == 0)
		return;

	struct chipset_power_state *ps = pmc_get_power_state();
	const bool latched = (ps && (ps->tco2_sts & TCO2_INTRD_DET)) ||
			     (tco_read_reg(TCO2_STS) & TCO2_INTRD_DET);

	if (mode == 1 && latched) {
		printk(BIOS_WARNING, "CHASSIS: JCI1 chassis intrusion detected!\n");
		for (int i = 0; i < 3; i++) {
			beep(1200, 80);
			mdelay(60);
		}
		tco_write_reg(TCO2_STS, TCO2_INTRD_DET);
	} else if (mode == 2) {
		printk(BIOS_INFO, "CHASSIS: Resetting JCI1 TCO2_STS intrusion latch\n");
		tco_write_reg(TCO2_STS, TCO2_INTRD_DET);
		if (ps)
			ps->tco2_sts &= ~TCO2_INTRD_DET;
	}
}

BOOT_STATE_INIT_ENTRY(BS_POST_DEVICE, BS_ON_ENTRY, check_chassis_intrusion, NULL);

/*
 * 4-LED hardware progress milestone #3 (Payload handoff):
 * All 4 EZ Debug LEDs OFF right as coreboot jumps into 64-bit EDK2 UEFI Payload.
 */
static void turn_off_ez_debug_leds(void *unused)
{
	gpio_output(GPP_H23, 1);
	gpio_output(GPP_H20, 1);
}

static void memory_works(void *unused)
{
	turn_off_ez_debug_leds(NULL);
	mem_recovery_success();
	peg_gen5_success();

	if (get_uint_option("post_beep", 0))
		beep(1000, 100);
}

BOOT_STATE_INIT_ENTRY(BS_PAYLOAD_BOOT, BS_ON_ENTRY, memory_works, NULL);
BOOT_STATE_INIT_ENTRY(BS_OS_RESUME, BS_ON_ENTRY, turn_off_ez_debug_leds, NULL);

static void log_pch_rp_endpoint(unsigned int devfn, const char *tag)
{
	const struct device *rp = pcidev_path_on_root(devfn);
	if (!rp || !rp->enabled || pci_read_config16(rp, PCI_VENDOR_ID) == 0xffff) {
		printk(BIOS_INFO, "%s: root port 00:%02x.%u not active\n",
		       tag, PCI_SLOT(devfn), PCI_FUNC(devfn));
		return;
	}
	size_t cap = pci_find_capability(rp, PCI_CAP_ID_PCIE);
	uint16_t lnksta = cap ? pci_read_config16(rp, cap + PCI_EXP_LNKSTA) : 0;
	const struct device *ep = rp->downstream ? rp->downstream->children : NULL;
	uint16_t vid = ep ? pci_read_config16(ep, PCI_VENDOR_ID) : 0xffff;
	uint16_t did = ep ? pci_read_config16(ep, PCI_DEVICE_ID) : 0xffff;
	printk(BIOS_INFO, "%s: 00:%02x.%u DLLLA=%u Gen%u x%u endpoint=%04x:%04x\n",
	       tag, PCI_SLOT(devfn), PCI_FUNC(devfn),
	       !!(lnksta & PCI_EXP_LNKSTA_DLLLA),
	       lnksta & 0xf, (lnksta >> 4) & 0x3f, vid, did);
}

static void onboard_nic_link_log(void *unused)
{
	log_pch_rp_endpoint(PCH_DEVFN_PCIE1, "LAN");
	/* When PcieRpFunctionSwap=1, physical RP15 (00:1d.6) swaps onto 00:1d.0 */
	log_pch_rp_endpoint(PCH_DEVFN_PCIE9, "WIFI");
}

BOOT_STATE_INIT_ENTRY(BS_DEV_ENUMERATE, BS_ON_EXIT, onboard_nic_link_log, NULL);

enum peg_link {
	PEG_LINK_OK,
	PEG_LINK_DEGRADED,
	PEG_LINK_DOWN,
};

static enum peg_link peg_link_state(void)
{
	const struct device *rp = pcidev_path_on_root(SA_DEVFN_CPU_PCIE1_0);
	const struct device *ep;
	size_t cap, ep_cap;

	/* FSP hides the port if nothing answered behind it */
	if (!rp || !rp->enabled || pci_read_config16(rp, PCI_VENDOR_ID) == 0xffff)
		return PEG_LINK_DOWN;

	cap = pci_find_capability(rp, PCI_CAP_ID_PCIE);
	if (!cap)
		return PEG_LINK_DOWN;

	const uint16_t lnksta = pci_read_config16(rp, cap + PCI_EXP_LNKSTA);
	const uint32_t lnkcap = pci_read_config32(rp, cap + PCI_EXP_LNKCAP);

	if (!(lnksta & PCI_EXP_LNKSTA_DLLLA)) {
		/* An empty slot is fine if slot presence detect reports empty */
		if ((pci_read_config16(rp, cap + PCI_EXP_FLAGS) & PCI_EXP_FLAGS_SLOT) &&
		    !(pci_read_config16(rp, cap + PCI_EXP_SLTSTA) & PCI_EXP_SLTSTA_PDS))
			return PEG_LINK_OK;
		return PEG_LINK_DOWN;
	}

	ep = rp->downstream ? rp->downstream->children : NULL;
	if (!ep || pci_read_config16(ep, PCI_VENDOR_ID) == 0xffff)
		return PEG_LINK_DOWN;

	ep_cap = pci_find_capability(ep, PCI_CAP_ID_PCIE);
	if (!ep_cap)
		return PEG_LINK_OK;

	const uint32_t ep_lnkcap = pci_read_config32(ep, ep_cap + PCI_EXP_LNKCAP);
	const unsigned int max_speed = MIN(lnkcap & 0xf, ep_lnkcap & 0xf);
	const unsigned int max_width = MIN((lnkcap >> 4) & 0x3f, (ep_lnkcap >> 4) & 0x3f);
	unsigned int speed = lnksta & 0xf;
	unsigned int width = (lnksta >> 4) & 0x3f;

	/*
	 * Only test Gen5 speed degradation when the installed card actually
	 * supports Gen5 (avoid misfiring on Gen1-idle straps of Gen3/Gen4 GPUs).
	 * If a Gen5 link came up slower or narrower, retrain once before failing.
	 */
	const bool check_speed = max_speed >= 5;
	if ((check_speed && speed < max_speed) || width < max_width) {
		uint16_t lnkctl = pci_read_config16(rp, cap + PCI_EXP_LNKCTL);
		pci_write_config16(rp, cap + PCI_EXP_LNKCTL, lnkctl | PCI_EXP_LNKCTL_RL);
		for (unsigned int ms = 0; ms < 50; ms++) {
			mdelay(1);
			const uint16_t cur = pci_read_config16(rp, cap + PCI_EXP_LNKSTA);
			if (!(cur & PCI_EXP_LNKSTA_LT) && (cur & PCI_EXP_LNKSTA_DLLLA))
				break;
		}
		const uint16_t retrained = pci_read_config16(rp, cap + PCI_EXP_LNKSTA);
		if (!(retrained & PCI_EXP_LNKSTA_DLLLA))
			return PEG_LINK_DOWN;
		speed = retrained & 0xf;
		width = (retrained >> 4) & 0x3f;
	}

	printk(BIOS_INFO, "PEG: link is Gen%u x%u, both ends support Gen%u x%u\n",
	       speed, width, max_speed, max_width);

	if ((check_speed && speed < max_speed) || width < max_width)
		return PEG_LINK_DEGRADED;

	return PEG_LINK_OK;
}

static void peg_link_check(void *unused)
{
	if (!peg_gen5_pending())
		return;

	switch (peg_link_state()) {
	case PEG_LINK_OK:
		break;
	case PEG_LINK_DEGRADED:
		printk(BIOS_WARNING, "PEG: degraded link, using Gen4 from the next boot on\n");
		peg_gen5_link_failed();
		break;
	case PEG_LINK_DOWN:
		printk(BIOS_ERR, "PEG: no link with Gen5 allowed, resetting to use Gen4\n");
		peg_gen5_link_failed();
		full_reset();
		break;
	}
}

BOOT_STATE_INIT_ENTRY(BS_DEV_ENUMERATE, BS_ON_EXIT, peg_link_check, NULL);

#if CONFIG(GENERATE_SMBIOS_TABLES)
u8 smbios_mainboard_feature_flags(void)
{
	return SMBIOS_FEATURE_FLAGS_HOSTING_BOARD | SMBIOS_FEATURE_FLAGS_REPLACEABLE;
}

smbios_wakeup_type smbios_system_wakeup_type(void)
{
	return SMBIOS_WAKEUP_TYPE_POWER_SWITCH;
}

const char *smbios_system_sku(void)
{
	return "PRO B760-VC WIFI HS BULK (MS-7D98)";
}

smbios_enclosure_type smbios_mainboard_enclosure_type(void)
{
	return SMBIOS_ENCLOSURE_DESKTOP;
}

void smbios_fill_dimm_locator(const struct dimm_info *dimm, struct smbios_type17 *t)
{
	char loc[32];
	char bank[16];
	const u8 ch = dimm->ctrlr_num ? dimm->ctrlr_num : dimm->channel_num;

	snprintf(loc, sizeof(loc), "Controller%u-DIMM%c%u",
		 ch, 'A' + (ch & 1U), (dimm->dimm_num & 1U) + 1U);
	t->device_locator = smbios_add_string(t->eos, loc);

	snprintf(bank, sizeof(bank), "BANK %u", ch);
	t->bank_locator = smbios_add_string(t->eos, bank);
}

static const struct port_information smbios_type8_info[] = {
	{ "PS2_USB1", CONN_NONE, "Keyboard", CONN_PS_2, TYPE_KEYBOARD_PORT },
	{ "PS2_USB1", CONN_NONE, "PS2Mouse", CONN_PS_2, TYPE_MOUSE_PORT },
	{ "PS2_USB1", CONN_NONE, "USB 2.0 Type-A Left", CONN_ACCESS_BUS_USB, TYPE_USB },
	{ "PS2_USB1", CONN_NONE, "USB 2.0 Type-A Right", CONN_ACCESS_BUS_USB, TYPE_USB },
	{ "DP_HDMI1", CONN_NONE, "DisplayPort", CONN_OTHER, TYPE_VIDEO_PORT },
	{ "DP_HDMI1", CONN_NONE, "HDMI", CONN_OTHER, TYPE_VIDEO_PORT },
	{ "USB_TYPEC1", CONN_NONE, "USB 3.2 Gen2 Type-C", CONN_USB_TYPE_C, TYPE_USB },
	{ "LAN_USB1", CONN_NONE, "2.5GbE RJ45 (RTL8125)", CONN_RJ_45, TYPE_NETWORK_PORT },
	{ "LAN_USB1", CONN_NONE, "USB 3.2 Gen2 Type-A Left", CONN_ACCESS_BUS_USB, TYPE_USB },
	{ "LAN_USB1", CONN_NONE, "USB 3.2 Gen2 Type-A Right", CONN_ACCESS_BUS_USB, TYPE_USB },
	{ "USB2_REAR", CONN_NONE, "USB 2.0 Type-A Bottom Left", CONN_ACCESS_BUS_USB, TYPE_USB },
	{ "USB2_REAR", CONN_NONE, "USB 2.0 Type-A Bottom Right", CONN_ACCESS_BUS_USB, TYPE_USB },
	{ "WIFI_ANT1", CONN_NONE, "Wi-Fi 6E / Bluetooth Antenna", CONN_OTHER, TYPE_OTHER_PORT },
	{ "AUDIO1", CONN_NONE, "Rear HD Audio (ALC897)", CONN_MINI_JACK_HEADPHONES, TYPE_AUDIO_PORT },
	{ "SATA5", CONN_SAS_SATA, "", CONN_NONE, TYPE_SATA },
	{ "SATA6", CONN_SAS_SATA, "", CONN_NONE, TYPE_SATA },
	{ "SATA7", CONN_SAS_SATA, "", CONN_NONE, TYPE_SATA },
	{ "SATA8", CONN_SAS_SATA, "", CONN_NONE, TYPE_SATA },
	{ "JUSB1 - Front USB 3.2 Gen1 Type-C", CONN_OTHER, "", CONN_NONE, TYPE_USB },
	{ "JUSB2 - Front USB 3.2 Gen1", CONN_OTHER, "", CONN_NONE, TYPE_USB },
	{ "JUSB3 - Internal USB 2.0", CONN_OTHER, "", CONN_NONE, TYPE_USB },
	{ "JUSB4 - Internal USB 2.0", CONN_OTHER, "", CONN_NONE, TYPE_USB },
	{ "JCOM1 - Serial Port", CONN_9_PIN_DUAL_INLINE, "", CONN_NONE, TYPE_SERIAL_PORT_16550A_COMPATIBLE },
	{ "JLPT1 - Parallel Port", CONN_25_PIN_DUAL_INLINE, "", CONN_NONE, TYPE_PARALLEL_PORT_ECP_EPP },
	{ "JTPM1 - TPM Module", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "JCI1 - Chassis Intrusion", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "JAUD1 - Front Panel Audio", CONN_OTHER, "", CONN_NONE, TYPE_AUDIO_PORT },
	{ "JFP1 - Front Panel Switches & LEDs", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "JFP2 - PC Speaker / Buzzer", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "JBAT1 - Clear CMOS", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "JRGB1 - 12V RGB LED", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "JARGB_V2_1 - 5V ARGB LED", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "JARGB_V2_2 - 5V ARGB LED", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "CPU_FAN1", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "PUMP_FAN1", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "SYS_FAN1", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "SYS_FAN2", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "SYS_FAN3", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "SYS_FAN4", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
	{ "SYS_FAN5", CONN_OTHER, "", CONN_NONE, TYPE_OTHER_PORT },
};

static int write_onboard_type41(unsigned long *current, int *handle, const char *name,
				u8 dev_type, u8 instance, bool enabled,
				u8 bus, u8 slot, u8 func)
{
	struct smbios_type41 *t = smbios_carve_table(*current,
						     SMBIOS_ONBOARD_DEVICES_EXTENDED_INFORMATION,
						     sizeof(*t), *handle);

	t->reference_designation = smbios_add_string(t->eos, name);
	t->device_type = dev_type;
	t->device_status = enabled ? 1 : 0;
	t->device_type_instance = instance;
	t->segment_group_number = enabled ? 0 : 0xffff;
	t->bus_number = enabled ? bus : 0xff;
	t->device_number = enabled ? slot : 0x1f;
	t->function_number = enabled ? func : 0x7;

	const int len = smbios_full_table_len(&t->header, t->eos);
	*current += len;
	*handle += 1;
	return len;
}

static bool probe_rp_endpoint_bus(unsigned int rp_devfn, u8 *out_bus)
{
	const struct device *rp = pcidev_path_on_root(rp_devfn);

	if (!rp || !rp->enabled || pci_read_config16(rp, PCI_VENDOR_ID) == 0xffff)
		return false;
	if (!rp->downstream || !rp->downstream->children)
		return false;
	if (pci_read_config16(rp->downstream->children, PCI_VENDOR_ID) == 0xffff)
		return false;

	*out_bus = rp->downstream->secondary;
	return true;
}

static int mainboard_smbios_data(struct device *dev, int *handle, unsigned long *current)
{
	if (dev->path.type != DEVICE_PATH_ROOT)
		return 0;

	int len = smbios_write_type8(current, handle, smbios_type8_info,
				     ARRAY_SIZE(smbios_type8_info));

	/*
	 * Enabled on_mainboard Ethernet & SATA nodes are emitted automatically
	 * by smbios_generate_type41_from_devtree(); emit Type 41 here when
	 * disabled in Setup (device_status = 0) and for Wi-Fi / HDA / xHCI.
	 */
	u8 lan_bus = 0xff;
	const bool lan_ok = probe_rp_endpoint_bus(PCH_DEVFN_PCIE1, &lan_bus);
	if (!lan_ok)
		len += write_onboard_type41(current, handle, "Onboard - RTL8125 2.5GbE Ethernet",
					    SMBIOS_DEVICE_TYPE_ETHERNET, 1, false, 0xff, 0, 0);

	u8 wifi_bus = 0xff;
	const bool wifi_ok = probe_rp_endpoint_bus(PCH_DEVFN_PCIE9, &wifi_bus) ||
			     probe_rp_endpoint_bus(PCH_DEVFN_PCIE15, &wifi_bus);
	len += write_onboard_type41(current, handle, "Onboard - RTL8852CE Wi-Fi 6E",
				    SMBIOS_DEVICE_TYPE_WIRELESS_LAN, 1, wifi_ok, wifi_bus, 0, 0);

	const bool sata_ok = is_devfn_enabled(PCH_DEVFN_SATA);
	if (!sata_ok)
		len += write_onboard_type41(current, handle, "Onboard - SATA AHCI Controller",
					    SMBIOS_DEVICE_TYPE_SATA, 1, false,
					    0, PCI_SLOT(PCH_DEVFN_SATA), PCI_FUNC(PCH_DEVFN_SATA));

	const bool hda_ok = is_devfn_enabled(PCH_DEVFN_HDA);
	len += write_onboard_type41(current, handle, "Onboard - Realtek ALC897 HD Audio",
				    SMBIOS_DEVICE_TYPE_SOUND, 1, hda_ok,
				    0, PCI_SLOT(PCH_DEVFN_HDA), PCI_FUNC(PCH_DEVFN_HDA));

	const bool xhci_ok = is_devfn_enabled(PCH_DEVFN_XHCI);
	len += write_onboard_type41(current, handle, "Onboard - USB 3.2 xHCI Controller",
				    SMBIOS_DEVICE_TYPE_OTHER, 1, xhci_ok,
				    0, PCI_SLOT(PCH_DEVFN_XHCI), PCI_FUNC(PCH_DEVFN_XHCI));

	return len;
}
#endif

static void mainboard_enable(struct device *dev)
{
#if CONFIG(GENERATE_SMBIOS_TABLES)
	if (dev->ops)
		dev->ops->get_smbios_data = mainboard_smbios_data;
#endif
}

struct chip_operations mainboard_ops = {
	.init = init_mainboard,
	.enable_dev = mainboard_enable,
};

void mainboard_update_soc_chip_config(struct soc_intel_alderlake_config *config)
{
	/*
	 * Keep usb2_ports[10] (1462:7d98 Mystic Light MCU) connected unless the
	 * dedicated USB-port disconnect option is turned off, because the MCU stays
	 * powered on +5V_DUAL and EDK2 needs USB access to send OEM 01 BB .. 00/01
	 * when "mystic_light_usb" turns the RGB LEDs off or on.
	 */
	if (!get_uint_option("mystic_light_usb_port", 1)) {
		printk(BIOS_INFO, "LED: Disconnecting Mystic Light USB2 Port 10 (1462:7d98)\n");
		config->usb2_ports[10].enable = 0;
	}

	const unsigned int wifi_mode = get_uint_option("onboard_wifi", 1);
	if (!ms7d98_bt_usb_enabled(wifi_mode)) {
		printk(BIOS_INFO, "WIFI: Disabling M.2 Wi-Fi Bluetooth USB port (usb2_ports[13])\n");
		config->usb2_ports[13].enable = 0;
	}

	/* Intel SpeedStep (EIST) & Speed Shift (HWP) */
	config->eist_enable = get_uint_option("eist_hwp", 1) != 0;

	/* CPU Max Temperature Limit -> TCC Activation Offset (read fused TjMax from MSR 0x1A2) */
	const unsigned int max_temp_c = get_uint_option("cpu_max_temp_c", 100);
	const uint8_t tj_max_c =
		(uint8_t)((rdmsr(MSR_TEMPERATURE_TARGET).lo >> 16) & 0xffU);
	config->tcc_offset = ms7d98_calc_tcc_offset(max_temp_c, tj_max_c);
	if (config->tcc_offset)
		printk(BIOS_INFO, "THERMAL: CPU Max Temp %u C -> TCC offset %u\n",
		       max_temp_c, config->tcc_offset);

	/* VR Acoustic Noise Mitigation & Slew Rate */
	const unsigned int acoustic = get_uint_option("vr_acoustic_mode", 0);
	if (acoustic >= 1 && acoustic <= 4) {
		config->acoustic_noise_mitigation = 1;
		for (int d = 0; d < NUM_VR_DOMAINS; d++) {
			config->fast_pkg_c_ramp_disable[d] = 1;
			config->slow_slew_rate[d] = (uint8_t)(acoustic - 1U);
		}
		printk(BIOS_INFO, "VR: Acoustic Noise Mitigation enabled (SlowSlewRate=%u)\n",
		       acoustic - 1U);
	}

	const unsigned int cooler = get_uint_option("cpu_cooler_profile",
						    MS7D98_COOLER_INTEL_DEFAULT);
	const unsigned int custom_pl1 = get_uint_option("custom_pl1_watts", 0);
	const unsigned int custom_pl2 = get_uint_option("custom_pl2_watts", 0);

	if (cooler != MS7D98_COOLER_INTEL_DEFAULT) {
		for (size_t i = 0; i < ARRAY_SIZE(config->power_limits_config); i++) {
			struct soc_power_limits_config *pl = &config->power_limits_config[i];
			if (!pl->tdp_pl1_override && !pl->tdp_pl2_override)
				continue;
			ms7d98_resolve_cooler_pl(cooler, custom_pl1, custom_pl2,
						 pl->tdp_pl1_override, pl->tdp_pl2_override,
						 &pl->tdp_pl1_override, &pl->tdp_pl2_override);
		}
		printk(BIOS_INFO, "COOLER: Applied MSI CPU Cooler Tuning profile %u\n", cooler);
	}
}

void mainboard_silicon_init_params(FSP_S_CONFIG *params)
{
	const struct device *igd = pcidev_path_on_root(SA_DEVFN_IGD);
	const bool in_recovery = mem_recovery_level() != MEM_LEVEL_USER;

	if (!igd || !igd->enabled || pci_read_config16(igd, PCI_VENDOR_ID) == 0xffff) {
		params->PeiGraphicsPeimInit = 0;
		params->GraphicsConfigPtr = 0;
	}

	/*
	 * Keep PCH root-port function swapping ENABLED (1, matching FSP-S default
	 * and stock MSI E7D98IMS.C70): M2_3 Wi-Fi (RTL8852CE) sits on physical
	 * PCH RP15 (00:1d.6) while RP9..RP14 (00:1d.0..5) are disabled.
	 */
	params->PcieRpFunctionSwap = 1;
	params->CpuPcieRpFunctionSwap = 0;

	/* Enable front-panel SATA Activity LED (GPP_E8 NF1 SATA_LEDB) & OEM PCH policy */
	params->SataLedEnable = 1;
	params->UsbPdoProgramming = 1;
	params->PchLegacyIoLowLatency = 1;
	params->PchDmiAspmCtrl = 0;

	if (get_uint_option("sata_hotplug", 0)) {
		static const uint8_t sata_ports[] = { 0, 1, 4, 5, 6, 7 };
		for (size_t i = 0; i < ARRAY_SIZE(sata_ports); i++)
			params->SataPortsHotPlug[sata_ports[i]] = 1;
	}

	params->SataSalpSupport = get_uint_option("sata_alpm", 0) ? 1 : 0;

	/* Optional per-slot PCH PCIe link speed caps (PCI_E3 = RP5 [4], M2_2 = RP25 [24]) */
	const uint8_t pci_e3_speed =
		ms7d98_clamp_pcie_gen_speed(get_uint_option("pci_e3_speed", 0));
	if (pci_e3_speed > 0) {
		params->PcieRpPcieSpeed[4] = pci_e3_speed;
		printk(BIOS_INFO, "PCIE: Capping PCI_E3 (PCH RP5 x4 slot) at Gen%u\n",
		       pci_e3_speed);
	}

	const uint8_t m2_2_speed =
		ms7d98_clamp_pcie_gen_speed(get_uint_option("m2_2_speed", 0));
	if (m2_2_speed > 0) {
		params->PcieRpPcieSpeed[24] = m2_2_speed;
		printk(BIOS_INFO, "PCIE: Capping M2_2 (PCH RP25 NVMe slot) at Gen%u\n",
		       m2_2_speed);
	}

	if (get_uint_option("vmd_enable", 0)) {
		params->VmdEnable = 1;
		params->VmdGlobalMapping = 1;
	}

	/* CPU Cooler IccMax & CPU Lite Load AC/DC Undervolting */
	const unsigned int cooler = get_uint_option("cpu_cooler_profile",
						    MS7D98_COOLER_INTEL_DEFAULT);
	params->IccMax[VR_DOMAIN_IA] =
		ms7d98_resolve_cooler_icc_max_quarter_amp(cooler, params->IccMax[VR_DOMAIN_IA]);

	uint16_t ac_ll = params->AcLoadline[VR_DOMAIN_IA];
	uint16_t dc_ll = params->DcLoadline[VR_DOMAIN_IA];
	const unsigned int lite_mode = get_uint_option("cpu_lite_load", MS7D98_LITE_LOAD_AUTO);
	if (ms7d98_resolve_cpu_lite_load(lite_mode,
					 get_uint_option("cpu_ac_loadline", 0),
					 get_uint_option("cpu_dc_loadline", 0),
					 in_recovery, ac_ll, dc_ll, &ac_ll, &dc_ll)) {
		params->AcLoadline[VR_DOMAIN_IA] = ac_ll;
		params->DcLoadline[VR_DOMAIN_IA] = dc_ll;
		printk(BIOS_INFO,
		       "VR: CPU Lite Load mode %u -> AC=%u.%02u mOhm, DC=%u.%02u mOhm\n",
		       lite_mode, ac_ll / 100U, ac_ll % 100U, dc_ll / 100U, dc_ll % 100U);
	}

	const unsigned int vlimit_mv = get_uint_option("cpu_vr_vlimit_mv", 0);
	if (!in_recovery && vlimit_mv >= 1250 && vlimit_mv <= 1650) {
		params->VrVoltageLimit[VR_DOMAIN_IA] = (uint16_t)vlimit_mv;
		printk(BIOS_INFO, "VR: Capping IA VR Voltage Limit at %u mV\n", vlimit_mv);
	}

	/* Fine-grained CPU Silicon Power, Lock, & Instruction Controls */
	params->TurboMode = get_uint_option("turbo_mode", 1) ? 1 : 0;
	params->EnableItbm = (params->TurboMode && get_uint_option("itbm_enable", 1)) ? 1 : 0;
	params->PmgCstCfgCtrlLock = get_uint_option("cfg_lock", 1) ? 1 : 0;
	params->AesEnable = get_uint_option("cpu_aes", 1) ? 1 : 0;

	if (get_uint_option("active_e_cores", 0xff) == 0 &&
	    !get_uint_option("avx_enable", 1)) {
		params->AvxDisable = 1;
		printk(BIOS_INFO, "CPU: Disabling AVX/AVX2 (pure P-core mode)\n");
	}

	if (!in_recovery) {
		const unsigned int max_ring = get_uint_option("max_ring_ratio", 0);
		if (max_ring >= 30 && max_ring <= 54) {
			params->MaxRingRatioLimit = (uint8_t)max_ring;
			printk(BIOS_INFO, "CPU: Capping Max Ring/LLC Ratio at %ux\n", max_ring);
		}

		const uint8_t oc_bins = (uint8_t)((rdmsr(MSR_FLEX_RATIO).lo >> 17) & 0x07U);
		const bool can_prog_trl = (rdmsr(MSR_PLATFORM_INFO).lo & BIT(28)) != 0 ||
					  (oc_bins > 0);

		const unsigned int p_max = get_uint_option("pcore_max_ratio", 0);
		if (can_prog_trl && p_max >= 30 && p_max <= 62) {
			const msr_t trl = rdmsr(MSR_TURBO_RATIO_LIMIT);
			const msr_t trc = rdmsr(MSR_TURBO_RATIO_LIMIT_CORES);
			const uint64_t lim64 = ((uint64_t)trl.hi << 32) | trl.lo;
			const uint64_t cnt64 = ((uint64_t)trc.hi << 32) | trc.lo;
			uint8_t ratios[8] = { 0 };
			uint8_t cores[8] = { 0 };

			if (ms7d98_build_turbo_ratio_limits(lim64, cnt64, p_max, 30, 62,
							    oc_bins, ratios, cores)) {
				memcpy(params->TurboRatioLimitRatio, ratios, sizeof(ratios));
				memcpy(params->TurboRatioLimitNumCore, cores, sizeof(cores));
				printk(BIOS_INFO,
				       "CPU: Applied P-Core Max Turbo Ratio Limit -> %ux\n",
				       ratios[0]);
			}
		}

		const unsigned int e_max = get_uint_option("ecore_max_ratio", 0);
		if (can_prog_trl && e_max >= 24 && e_max <= 48 &&
		    cpu_is_hybrid_supported() &&
		    get_uint_option("active_e_cores", 0xff) != 0) {
			const msr_t etrc = rdmsr(MSR_ATOM_TURBO_RATIO_LIMIT_CORES);
			const uint64_t ecnt64 = ((uint64_t)etrc.hi << 32) | etrc.lo;
			if (ecnt64 != 0) {
				const msr_t etrl = rdmsr(MSR_ATOM_TURBO_RATIO_LIMIT);
				const uint64_t elim64 = ((uint64_t)etrl.hi << 32) | etrl.lo;
				uint8_t eratios[8] = { 0 };
				uint8_t ecores[8] = { 0 };

				if (ms7d98_build_turbo_ratio_limits(elim64, ecnt64, e_max, 24, 48,
								    oc_bins, eratios, ecores)) {
					memcpy(params->AtomTurboRatioLimitRatio, eratios,
					       sizeof(eratios));
					memcpy(params->AtomTurboRatioLimitNumCore, ecores,
					       sizeof(ecores));
					printk(BIOS_INFO,
					       "CPU: Applied E-Core Max Turbo Ratio Limit -> %ux\n",
					       eratios[0]);
				}
			}
		}
	}

	if (!get_uint_option("energy_efficient_turbo", 1)) {
		params->EnergyEfficientTurbo = 0;
		params->RaceToHalt = 0;
	}

	if (!get_uint_option("eist_hwp", 1)) {
		params->Eist = 0;
		params->Hwp = 0;
		params->EnergyEfficientPState = 0;
		params->EnergyEfficientTurbo = 0;
	}

	if (params->TccActivationOffset > 0)
		params->TccOffsetClamp = 1;

	if (!get_uint_option("cpu_cstates", 1)) {
		params->Cx = 0;
		params->C1e = 0;
		params->C1StateAutoDemotion = 0;
		params->PkgCStateDemotion = 0;
		params->PkgCStateLimit = LIMIT_C0_C1;
	} else {
		params->C1e = get_uint_option("cpu_c1e", 1) ? 1 : 0;
		const unsigned int pkg_limit = get_uint_option("pkg_cstate_limit", 0xfe);
		if (pkg_limit != 0xfe)
			params->PkgCStateLimit = (uint8_t)pkg_limit;
	}

	/*
	 * Optional PCIe in-band ASPM (L0s / L1 / L0s+L1). Clock PM and L1.1/L1.2
	 * Substates remain disabled because all 9 board PCIe clocks are free-running
	 * without SRCCLKREQ# routing.
	 */
	const unsigned int aspm = get_uint_option("pcie_aspm_mode", 0);
	if (aspm >= 1 && aspm <= 3) {
		for (size_t i = 0; i < ARRAY_SIZE(params->CpuPcieRpAspm); i++) {
			params->CpuPcieRpAspm[i] = (uint8_t)aspm;
			params->CpuPcieRpL1Substates[i] = 0;
			params->CpuPcieRpEnableCpm[i] = 0;
		}
		for (size_t i = 0; i < ARRAY_SIZE(params->PcieRpAspm); i++) {
			params->PcieRpAspm[i] = (uint8_t)aspm;
			params->PcieRpL1Substates[i] = 0;
			params->PcieRpEnableCpm[i] = 0;
		}
		printk(BIOS_INFO, "PCIE: Applied in-band ASPM mode %u across root ports\n", aspm);
	}
}
