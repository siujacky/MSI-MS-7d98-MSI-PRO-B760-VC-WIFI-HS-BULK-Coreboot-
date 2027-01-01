/* SPDX-License-Identifier: GPL-2.0-only */

#include <cbmem.h>
#include <commonlib/memory_info.h>
#include <cpu/cpu.h>
#include <cpu/x86/msr.h>
#include <device/device.h>
#include <device/mmio.h>
#include <device/pci.h>
#include <device/pci_def.h>
#include <device/pci_ops.h>
#include <device/smbus_host.h>
#include <drivers/crb/tpm.h>
#include <intelblocks/cpulib.h>
#include <intelblocks/msr.h>
#include <option.h>
#include <soc/pci_devs.h>
#include <stdio.h>
#include <string.h>
#include <superio/nuvoton/nct6687d/nct6687d_ec.h>
#include <types.h>
#include "hwmon_explorer.h"
#include "oem_features.h"

#define MS7D98_EC_BASE			0xa20
#define IA32_THERM_STATUS_MSR		0x19c
#define IA32_PACKAGE_THERM_STATUS_MSR	0x1b1
#define MSR_ATOM_TURBO_RATIO_LIMIT	0x650
#define MSR_ATOM_TURBO_RATIO_LIMIT_CORES 0x651

static bool read_spd5118_slot_millic(uint8_t ch, uint8_t dimm, int *out_millic)
{
	const uint16_t smbus_base = ms7d98_get_smbus_io_base();
	if (!smbus_base || ch >= 2 || dimm >= 2)
		return false;

	const uint8_t addr = (uint8_t)(0x50U + ch * 2U + dimm);
	int mr11 = do_smbus_read_byte(smbus_base, addr, MS7D98_SPD5118_REG_PAGE_SEL);
	if (mr11 < 0)
		return false;

	if ((mr11 & 0x07) != 0) {
		if (get_uint_option("spd_write_disable", 0))
			return false;
		if (do_smbus_write_byte(smbus_base, addr, MS7D98_SPD5118_REG_PAGE_SEL, 0x00) < 0)
			return false;
	}

	const int mr0 = do_smbus_read_byte(smbus_base, addr, MS7D98_SPD5118_REG_TYPE_MSB);
	const int mr1 = do_smbus_read_byte(smbus_base, addr, MS7D98_SPD5118_REG_TYPE_LSB);
	if (!ms7d98_spd5118_is_hub(mr0, mr1))
		return false;

	const int w = do_smbus_read_word(smbus_base, addr, MS7D98_SPD5118_REG_TEMP_WORD);
	if (w < 0)
		return false;

	return ms7d98_spd5118_decode_millic((uint16_t)w, out_millic);
}

static void read_ec_temp_tenths(uint8_t idx, int *deg_c, int *half_c)
{
	const uint8_t hi = nct6687d_ec_read_page(MS7D98_EC_BASE, 1, (uint8_t)(2U * idx));
	const uint8_t lo = nct6687d_ec_read_page(MS7D98_EC_BASE, 1, (uint8_t)(2U * idx + 1U));

	*deg_c = (int)(int8_t)hi;
	*half_c = (lo & 0x80U) ? 5 : 0;
}

static uint32_t read_ec_rail_mv(enum ms7d98_voltage_rail rail, uint8_t reg_hi)
{
	const uint8_t hi = nct6687d_ec_read_page(MS7D98_EC_BASE, 1, reg_hi);
	const uint8_t lo = nct6687d_ec_read_page(MS7D98_EC_BASE, 1, (uint8_t)(reg_hi + 1U));

	return ms7d98_scale_board_rail_mv(rail, hi, lo);
}

static void read_ec_fan(unsigned int fan_1based, uint16_t *rpm, unsigned int *pwm_pct)
{
	const uint8_t r_hi = (uint8_t)(0x40U + 2U * (fan_1based - 1U));
	const uint8_t hi = nct6687d_ec_read_page(MS7D98_EC_BASE, 1, r_hi);
	const uint8_t lo = nct6687d_ec_read_page(MS7D98_EC_BASE, 1, (uint8_t)(r_hi + 1U));
	/* Confirmed on live MS-7D98 silicon: EC Page 1 PWM duty is 1 byte/fan at 0x60..0x66 */
	const uint8_t duty = nct6687d_ec_read_page(MS7D98_EC_BASE, 1,
						   (uint8_t)(0x60U + (fan_1based - 1U)));

	*rpm = (uint16_t)(((uint16_t)hi << 8) | lo);
	*pwm_pct = ms7d98_ec_duty_to_pct(duty);
}

static void get_cpu_tjmax_and_dts(unsigned int *tjmax_out, unsigned int *throttle_c_out,
				  int *pkg_dts_out)
{
	const msr_t targ = rdmsr(MSR_TEMPERATURE_TARGET);
	const unsigned int tjmax = ((targ.lo >> 16) & 0xffU) ? ((targ.lo >> 16) & 0xffU) : 100U;
	const unsigned int tcc_off = (targ.lo >> 24) & 0x3fU;
	msr_t sts = rdmsr(IA32_PACKAGE_THERM_STATUS_MSR);
	if (!(sts.lo & BIT(31)))
		sts = rdmsr(IA32_THERM_STATUS_MSR);
	const unsigned int readout = (sts.lo & BIT(31)) ? ((sts.lo >> 16) & 0x7fU) : 0U;

	*tjmax_out = tjmax;
	*throttle_c_out = (tcc_off < tjmax) ? (tjmax - tcc_off) : tjmax;
	*pkg_dts_out = (int)tjmax - (int)readout;
}

void ms7d98_hwmon_cpu_temp_cb(struct sm_object *new)
{
	static char buf[112];
	unsigned int tjmax = 100, throttle_c = 100;
	int dts_c = 0, peci_c = 0, peci_half = 0;

	get_cpu_tjmax_and_dts(&tjmax, &throttle_c, &dts_c);
	read_ec_temp_tenths(0, &peci_c, &peci_half);

	snprintf(buf, sizeof(buf),
		 "CPU Temp: %d C (DTS) | %d.%d C (PECI) | Throttle Limit: %u C (TjMax %u C)",
		 dts_c, peci_c, peci_half, throttle_c, tjmax);
	new->sm_comment.ui_name = buf;
}

void ms7d98_hwmon_board_temps_cb(struct sm_object *new)
{
	static char buf[112];
	int sys_c, sys_h, mos_c, mos_h, pch_c, pch_h, aux_c, aux_h;

	read_ec_temp_tenths(1, &sys_c, &sys_h);
	read_ec_temp_tenths(2, &mos_c, &mos_h);
	read_ec_temp_tenths(3, &pch_c, &pch_h);
	read_ec_temp_tenths(4, &aux_c, &aux_h);

	snprintf(buf, sizeof(buf),
		 "Board Temps: System %d.%d C | VRM/MOS %d.%d C | PCH %d.%d C | Aux %d.%d C",
		 sys_c, sys_h, mos_c, mos_h, pch_c, pch_h, aux_c, aux_h);
	new->sm_comment.ui_name = buf;
}

void ms7d98_hwmon_ddr5_temps_cb(struct sm_object *new)
{
	static char buf[128];
	static const char *const slot_names[2][2] = {
		{ "DIMMA1", "DIMMA2" },
		{ "DIMMB1", "DIMMB2" },
	};
	int n = snprintf(buf, sizeof(buf), "DDR5 Temps (SPD5118): ");
	size_t pos = (n > 0 && (size_t)n < sizeof(buf)) ? (size_t)n : 0;
	unsigned int found = 0;

	for (uint8_t ch = 0; ch < 2; ch++) {
		for (uint8_t dimm = 0; dimm < 2; dimm++) {
			int millic = 0;
			if (!read_spd5118_slot_millic(ch, dimm, &millic) || pos + 1 >= sizeof(buf))
				continue;
			bool neg = false;
			unsigned int deg = 0, tenths = 0;
			ms7d98_millic_to_deg_tenths(millic, &neg, &deg, &tenths);
			n = snprintf(buf + pos, sizeof(buf) - pos,
				     "%s%s %s%u.%u C",
				     found ? " | " : "",
				     slot_names[ch][dimm],
				     neg ? "-" : "", deg, tenths);
			if (n > 0) {
				const size_t rem = sizeof(buf) - pos;
				pos += ((size_t)n < rem) ? (size_t)n : (rem - 1);
			}
			found++;
		}
	}

	if (!found)
		snprintf(buf, sizeof(buf),
			 "DDR5 Temps (SPD5118): No Active SPD5118 DIMM Sensor");
	new->sm_comment.ui_name = buf;
}

void ms7d98_hwmon_volt_core_cb(struct sm_object *new)
{
	static char buf[112];
	const uint32_t vcore_mv = read_ec_rail_mv(MS7D98_RAIL_VCORE, 0x24);
	const uint32_t cpusa_mv = read_ec_rail_mv(MS7D98_RAIL_CPUSA, 0x2c);
	const uint32_t dram_mv = read_ec_rail_mv(MS7D98_RAIL_DRAM, 0x28);

	snprintf(buf, sizeof(buf),
		 "Core & DRAM Voltages: CPU Vcore %u.%03u V | CPU SA %u.%03u V | DRAM %u.%03u V",
		 vcore_mv / 1000U, vcore_mv % 1000U,
		 cpusa_mv / 1000U, cpusa_mv % 1000U,
		 dram_mv / 1000U, dram_mv % 1000U);
	new->sm_comment.ui_name = buf;
}

void ms7d98_hwmon_volt_psu_cb(struct sm_object *new)
{
	static char buf[112];
	const uint32_t v12_mv = read_ec_rail_mv(MS7D98_RAIL_12V, 0x20);
	const uint32_t v5_mv = read_ec_rail_mv(MS7D98_RAIL_5V, 0x22);
	const uint32_t v33_mv = read_ec_rail_mv(MS7D98_RAIL_3V3, 0x30);

	snprintf(buf, sizeof(buf),
		 "PSU Power Rails: +12V: %u.%03u V | +5V: %u.%03u V | +3.3V (VCC): %u.%03u V",
		 v12_mv / 1000U, v12_mv % 1000U,
		 v5_mv / 1000U, v5_mv % 1000U,
		 v33_mv / 1000U, v33_mv % 1000U);
	new->sm_comment.ui_name = buf;
}

void ms7d98_hwmon_fan_cpu_pump_cb(struct sm_object *new)
{
	static char buf[112];
	uint16_t cpu_rpm = 0, pump_rpm = 0;
	unsigned int cpu_pwm = 0, pump_pwm = 0;

	read_ec_fan(1, &cpu_rpm, &cpu_pwm);
	read_ec_fan(2, &pump_rpm, &pump_pwm);

	snprintf(buf, sizeof(buf),
		 "CPU & Pump Headers: CPU_FAN1 %u RPM (%u%%) | PUMP_FAN1 %u RPM (%u%%)",
		 cpu_rpm, cpu_pwm, pump_rpm, pump_pwm);
	new->sm_comment.ui_name = buf;
}

void ms7d98_hwmon_fan_sys1_3_cb(struct sm_object *new)
{
	static char buf[120];
	uint16_t r1 = 0, r2 = 0, r3 = 0;
	unsigned int p1 = 0, p2 = 0, p3 = 0;

	read_ec_fan(3, &r1, &p1);
	read_ec_fan(4, &r2, &p2);
	read_ec_fan(5, &r3, &p3);

	snprintf(buf, sizeof(buf),
		 "Chassis Fans 1-3: SYS_FAN1 %u RPM (%u%%) | SYS_FAN2 %u RPM (%u%%) | SYS_FAN3 %u RPM (%u%%)",
		 r1, p1, r2, p2, r3, p3);
	new->sm_comment.ui_name = buf;
}

void ms7d98_hwmon_fan_sys4_5_cb(struct sm_object *new)
{
	static char buf[112];
	uint16_t r4 = 0, r5 = 0;
	unsigned int p4 = 0, p5 = 0;

	read_ec_fan(6, &r4, &p4);
	read_ec_fan(7, &r5, &p5);

	snprintf(buf, sizeof(buf),
		 "Chassis Fans 4-5: SYS_FAN4 %u RPM (%u%%) | SYS_FAN5 %u RPM (%u%%)",
		 r4, p4, r5, p5);
	new->sm_comment.ui_name = buf;
}

static void read_cpu_brand(char *out, size_t out_len)
{
	uint32_t regs[12];
	char raw[49];

	if (cpuid_eax(0x80000000U) < 0x80000004U) {
		snprintf(out, out_len, "Intel LGA1700 Processor");
		return;
	}

	for (uint32_t i = 0; i < 3; i++) {
		struct cpuid_result r = cpuid(0x80000002U + i);
		regs[i * 4 + 0] = r.eax;
		regs[i * 4 + 1] = r.ebx;
		regs[i * 4 + 2] = r.ecx;
		regs[i * 4 + 3] = r.edx;
	}
	memcpy(raw, regs, 48);
	raw[48] = '\0';

	const char *p = raw;
	while (*p == ' ')
		p++;
	snprintf(out, out_len, "%s", p);
}

void ms7d98_explorer_cpu_cb(struct sm_object *new)
{
	static char buf[120];
	char brand[52];

	read_cpu_brand(brand, sizeof(brand));
	const uint32_t fms = cpuid_eax(1);
	const msr_t ucode = rdmsr(IA32_BIOS_SIGN_ID);

	snprintf(buf, sizeof(buf), "CPU: %s (CPUID 0x%06x, uCode 0x%x)",
		 brand, fms, ucode.hi);
	new->sm_comment.ui_name = buf;
}

void ms7d98_explorer_power_cb(struct sm_object *new)
{
	static char buf[136];
	unsigned int threads = 0;
	struct device *cpu = NULL;

	while ((cpu = dev_find_path(cpu, DEVICE_PATH_APIC)) != NULL) {
		if (cpu->enabled)
			threads++;
	}

	const msr_t lim = rdmsr(MSR_PKG_POWER_LIMIT);
	const unsigned int pl1_w = (lim.lo & PKG_POWER_LIMIT_MASK) / 8U;
	const unsigned int pl2_w = (lim.hi & PKG_POWER_LIMIT_MASK) / 8U;
	const msr_t trl = rdmsr(MSR_TURBO_RATIO_LIMIT);
	const unsigned int p_1c = trl.lo & 0xffU;
	const unsigned int p_all = (trl.hi >> 24) & 0xffU ? ((trl.hi >> 24) & 0xffU) : p_1c;

	if (cpu_is_hybrid_supported() && get_uint_option("active_e_cores", 0xff) != 0) {
		const msr_t ec_cnt = rdmsr(MSR_ATOM_TURBO_RATIO_LIMIT_CORES);
		if (ec_cnt.lo & 0xffU) {
			const msr_t ec_trl = rdmsr(MSR_ATOM_TURBO_RATIO_LIMIT);
			const unsigned int e_max = ec_trl.lo & 0xffU;
			snprintf(buf, sizeof(buf),
				 "CPU Topology & Limits: %u Threads | P-Turbo %ux/%ux, E-Turbo %ux | PL1 %u W / PL2 %u W",
				 threads, p_1c, p_all, e_max, pl1_w, pl2_w);
			new->sm_comment.ui_name = buf;
			return;
		}
	}

	snprintf(buf, sizeof(buf),
		 "CPU Topology & Limits: %u Logical Threads | P-Core Turbo %ux/%ux | PL1 %u W / PL2 %u W",
		 threads, p_1c, p_all, pl1_w, pl2_w);
	new->sm_comment.ui_name = buf;
}

static uint8_t dimm_phys_channel(const struct dimm_info *d)
{
	/* Raptor Lake DDR5 exposes two MCs (ctrlr_num 0 = Channel A, 1 = Channel B) */
	return d->ctrlr_num ? d->ctrlr_num : d->channel_num;
}

static const struct dimm_info *find_slot_dimm(const struct memory_info *mi,
					      uint8_t ch, uint8_t dimm)
{
	if (!mi)
		return NULL;
	for (uint8_t i = 0; i < mi->dimm_cnt && i < DIMM_INFO_TOTAL; i++) {
		const struct dimm_info *d = &mi->dimm[i];
		if (d->dimm_size > 0 && dimm_phys_channel(d) == ch && d->dimm_num == dimm)
			return d;
	}
	return NULL;
}

void ms7d98_explorer_mem_summary_cb(struct sm_object *new)
{
	static char buf[120];
	const struct memory_info *mi = cbmem_find(CBMEM_ID_MEMINFO);

	if (!mi || mi->dimm_cnt == 0) {
		new->sm_comment.ui_name = "Memory-Z Summary: CBMEM memory_info unavailable";
		return;
	}

	uint32_t total_mib = 0;
	uint16_t speed_mts = 0, max_mts = 0, vdd_mv = 0;
	bool ch_present[2] = { false, false };

	for (uint8_t i = 0; i < mi->dimm_cnt && i < DIMM_INFO_TOTAL; i++) {
		const struct dimm_info *d = &mi->dimm[i];
		if (!d->dimm_size)
			continue;
		total_mib += d->dimm_size;
		const uint8_t pch = dimm_phys_channel(d);
		if (pch < 2)
			ch_present[pch] = true;
		if (d->configured_speed_mts)
			speed_mts = d->configured_speed_mts;
		else if (d->ddr_frequency)
			speed_mts = d->ddr_frequency;
		if (d->max_speed_mts > max_mts)
			max_mts = d->max_speed_mts;
		if (d->vdd_voltage)
			vdd_mv = d->vdd_voltage;
	}

	snprintf(buf, sizeof(buf),
		 "Memory-Z Total: %u GiB DDR5 @ %u MT/s (%s-Channel, Max SPD %u MT/s, VDD %u mV)",
		 total_mib / 1024U, speed_mts,
		 (ch_present[0] && ch_present[1]) ? "Dual" : "Single",
		 max_mts, vdd_mv);
	new->sm_comment.ui_name = buf;
}

static void format_dimm_slot(char *buf, size_t len, const char *slot_name,
			     uint8_t ch, uint8_t dimm)
{
	const struct memory_info *mi = cbmem_find(CBMEM_ID_MEMINFO);
	const struct dimm_info *d = find_slot_dimm(mi, ch, dimm);

	const char ch_letter = (ch == 0) ? 'A' : 'B';

	if (!d) {
		snprintf(buf, len, "%s (Ch%c D%u): Empty", slot_name, ch_letter, dimm);
		return;
	}

	char part[DIMM_INFO_PART_NUMBER_SIZE];
	memcpy(part, d->module_part_number, sizeof(part));
	part[sizeof(part) - 1] = '\0';
	for (int i = (int)strlen(part) - 1; i >= 0 && part[i] == ' '; i--)
		part[i] = '\0';
	const char *p = part;
	while (*p == ' ')
		p++;

	const uint16_t mts = d->configured_speed_mts ? d->configured_speed_mts : d->ddr_frequency;
	int millic = 0;
	if (read_spd5118_slot_millic(ch, dimm, &millic)) {
		bool neg = false;
		unsigned int deg = 0, tenths = 0;
		ms7d98_millic_to_deg_tenths(millic, &neg, &deg, &tenths);
		snprintf(buf, len, "%s (Ch%c D%u): %u GiB DDR5-%u (%uR, %s, %u mV, %s%u.%u C)",
			 slot_name, ch_letter, dimm, d->dimm_size / 1024U, mts,
			 d->rank_per_dimm ? d->rank_per_dimm : 1U,
			 *p ? p : "DDR5 Module", d->vdd_voltage,
			 neg ? "-" : "", deg, tenths);
		return;
	}

	snprintf(buf, len, "%s (Ch%c D%u): %u GiB DDR5-%u (%uR, %s, %u mV)",
		 slot_name, ch_letter, dimm, d->dimm_size / 1024U, mts,
		 d->rank_per_dimm ? d->rank_per_dimm : 1U,
		 *p ? p : "DDR5 Module", d->vdd_voltage);
}

void ms7d98_explorer_dimm_a1_cb(struct sm_object *new)
{
	static char buf[112];
	format_dimm_slot(buf, sizeof(buf), "DIMMA1", 0, 0);
	new->sm_comment.ui_name = buf;
}

void ms7d98_explorer_dimm_a2_cb(struct sm_object *new)
{
	static char buf[112];
	format_dimm_slot(buf, sizeof(buf), "DIMMA2", 0, 1);
	new->sm_comment.ui_name = buf;
}

void ms7d98_explorer_dimm_b1_cb(struct sm_object *new)
{
	static char buf[112];
	format_dimm_slot(buf, sizeof(buf), "DIMMB1", 1, 0);
	new->sm_comment.ui_name = buf;
}

void ms7d98_explorer_dimm_b2_cb(struct sm_object *new)
{
	static char buf[112];
	format_dimm_slot(buf, sizeof(buf), "DIMMB2", 1, 1);
	new->sm_comment.ui_name = buf;
}

static const char *pci_class_short(uint8_t base_class, uint8_t sub_class)
{
	switch (base_class) {
	case 0x01:
		return (sub_class == 0x08) ? "NVMe" : "Storage";
	case 0x02:
		return (sub_class == 0x80) ? "Wi-Fi" : "NIC";
	case 0x03:
		return "GPU";
	case 0x04:
		return "Audio";
	case 0x0c:
		return "USB/Serial";
	default:
		return "PCIe";
	}
}

static void describe_rp_slot(char *out, size_t out_len, unsigned int rp_devfn)
{
	const struct device *rp = pcidev_path_on_root(rp_devfn);

	if (!rp || !rp->enabled || pci_read_config16(rp, PCI_VENDOR_ID) == 0xffff) {
		snprintf(out, out_len, "Empty");
		return;
	}

	const size_t cap = pci_find_capability(rp, PCI_CAP_ID_PCIE);
	const uint16_t lnksta = cap ? pci_read_config16(rp, cap + PCI_EXP_LNKSTA) : 0;
	if (!(lnksta & PCI_EXP_LNKSTA_DLLLA)) {
		snprintf(out, out_len, "Empty");
		return;
	}

	const unsigned int gen = lnksta & 0xfU;
	const unsigned int width = (lnksta >> 4) & 0x3fU;
	const struct device *ep = rp->downstream ? rp->downstream->children : NULL;

	if (!ep || pci_read_config16(ep, PCI_VENDOR_ID) == 0xffff) {
		snprintf(out, out_len, "Gen%u x%u", gen, width);
		return;
	}

	const uint16_t vid = pci_read_config16(ep, PCI_VENDOR_ID);
	const uint16_t did = pci_read_config16(ep, PCI_DEVICE_ID);
	const uint8_t cls = pci_read_config8(ep, PCI_CLASS_DEVICE + 1);
	const uint8_t sub = pci_read_config8(ep, PCI_CLASS_DEVICE);

	snprintf(out, out_len, "Gen%u x%u [%s %04x:%04x]",
		 gen, width, pci_class_short(cls, sub), vid, did);
}

void ms7d98_explorer_pcie1_cb(struct sm_object *new)
{
	static char buf[112];
	char desc[64];

	describe_rp_slot(desc, sizeof(desc), SA_DEVFN_CPU_PCIE1_0);
	snprintf(buf, sizeof(buf), "PCI_E1 (CPU Primary x16 Slot): %s", desc);
	new->sm_comment.ui_name = buf;
}

void ms7d98_explorer_m2_nvme_cb(struct sm_object *new)
{
	static char buf[120];
	char m2_1[48], m2_2[48];

	describe_rp_slot(m2_1, sizeof(m2_1), SA_DEVFN_CPU_PCIE6_0);
	describe_rp_slot(m2_2, sizeof(m2_2), PCH_DEVFN_PCIE25);
	snprintf(buf, sizeof(buf), "M.2 NVMe Slots: M2_1 (CPU) %s | M2_2 (PCH) %s",
		 m2_1, m2_2);
	new->sm_comment.ui_name = buf;
}

void ms7d98_explorer_pch_slots_cb(struct sm_object *new)
{
	static char buf[192];
	char e3[40], e2[40], e4[40], e5[40];

	describe_rp_slot(e3, sizeof(e3), PCH_DEVFN_PCIE5);
	describe_rp_slot(e2, sizeof(e2), PCH_DEVFN_PCIE2);
	describe_rp_slot(e4, sizeof(e4), PCH_DEVFN_PCIE3);
	describe_rp_slot(e5, sizeof(e5), PCH_DEVFN_PCIE4);
	snprintf(buf, sizeof(buf), "PCH Slots: PCI_E3 %s | E2 %s | E4 %s | E5 %s",
		 e3, e2, e4, e5);
	new->sm_comment.ui_name = buf;
}

void ms7d98_explorer_onboard_cb(struct sm_object *new)
{
	static char buf[192];
	char lan[44], wifi[44];

	describe_rp_slot(lan, sizeof(lan), PCH_DEVFN_PCIE1);
	/* Physical RP15 swaps onto 00:1d.0 (PCH_DEVFN_PCIE9) when PcieRpFunctionSwap=1 */
	describe_rp_slot(wifi, sizeof(wifi), PCH_DEVFN_PCIE9);
	if (strcmp(wifi, "Empty") == 0)
		describe_rp_slot(wifi, sizeof(wifi), PCH_DEVFN_PCIE15);

	const bool hda = is_devfn_enabled(PCH_DEVFN_HDA);
	const bool vmd = is_devfn_enabled(SA_DEVFN_VMD);
	const unsigned int rebar_bits = pci_max_resizable_bar_bits(NULL);
	const char *rebar_str = (rebar_bits >= 35U) ? "32G" :
				(rebar_bits == 34U) ? "16G" :
				(rebar_bits == 33U) ? "8G" : "Off";
	const char *tpm_str = crb_tpm_is_active() ? "PTT 2.0" :
		(read32p(CONFIG_TPM_TIS_BASE_ADDRESS + 0x0f00U) != 0xffffffffU) ?
		"dTPM 2.0" : "Off";

	snprintf(buf, sizeof(buf),
		 "Onboard: 2.5GbE %s | M2_3 %s | Audio %s | TPM %s | ReBAR %s | VMD %s",
		 lan, wifi, hda ? "On" : "Off", tpm_str, rebar_str,
		 vmd ? "RAID" : "Off");
	new->sm_comment.ui_name = buf;
}

static const char *probe_sata_port_speed(uintptr_t abar, unsigned int port)
{
	if (!abar)
		return "Off";
	const uint32_t ssts = read32p(abar + 0x100U + port * 0x80U + 0x28U);
	if ((ssts & 0x0fU) != 0x03U)
		return "Empty";
	switch ((ssts >> 4) & 0x0fU) {
	case 3:
		return "6Gb/s";
	case 2:
		return "3Gb/s";
	case 1:
		return "1.5Gb/s";
	default:
		return "Link";
	}
}

void ms7d98_explorer_sata_cb(struct sm_object *new)
{
	static char buf[120];
	const struct device *sata = pcidev_path_on_root(PCH_DEVFN_SATA);

	if (!sata || !sata->enabled || pci_read_config16(sata, PCI_VENDOR_ID) == 0xffff) {
		new->sm_comment.ui_name =
			is_devfn_enabled(SA_DEVFN_VMD) ?
			"SATA Ports (SATA5..SATA8): Mapped under Intel VMD RAID Controller" :
			"SATA Ports (SATA5..SATA8): Controller Disabled";
		return;
	}

	const uint16_t cmd = pci_read_config16(sata, PCI_COMMAND);
	const uint32_t bar5 = pci_read_config32(sata, PCI_BASE_ADDRESS_5) & ~0x0fU;
	const uintptr_t abar = ((cmd & PCI_COMMAND_MEMORY) && bar5 && bar5 != 0xfffffff0U) ?
			       (uintptr_t)bar5 : 0;

	/* Physical connectors SATA5..SATA8 map to PCH SATA ports 4..7 */
	snprintf(buf, sizeof(buf),
		 "SATA Ports: SATA5 %s | SATA6 %s | SATA7 %s | SATA8 %s",
		 probe_sata_port_speed(abar, 4),
		 probe_sata_port_speed(abar, 5),
		 probe_sata_port_speed(abar, 6),
		 probe_sata_port_speed(abar, 7));
	new->sm_comment.ui_name = buf;
}
