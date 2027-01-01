/* SPDX-License-Identifier: GPL-2.0-only */

#include <boot/coreboot_tables.h>
#include <drivers/option/cfr_frontend.h>
#include <intelblocks/cfr.h>
#include <intelblocks/pmclib.h>
#include <intelblocks/tco.h>
#include <soc/cfr.h>
#include <soc/pm.h>
#include <soc/smbus.h>
#include "hwmon_explorer.h"
#include "mem_recovery.h"
#include "oem_features.h"
#include "peg_speed.h"

/* =========================================================================
 * 1. Board Explorer & Memory-Z (Live Hardware Inventory & Slot Inspector)
 * ========================================================================= */
static const struct sm_object exp_cpu = SM_DECLARE_COMMENT({
	.ui_name	= "CPU Model",
	.ui_helptext	= "Installed LGA1700 processor brand, CPUID stepping, and microcode patch.",
}, WITH_CALLBACK(ms7d98_explorer_cpu_cb));

static const struct sm_object exp_power = SM_DECLARE_COMMENT({
	.ui_name	= "CPU Topology & Limits",
	.ui_helptext	= "Active logical threads, programmed RAPL PL1/PL2 limits, and boot ratio.",
}, WITH_CALLBACK(ms7d98_explorer_power_cb));

static const struct sm_object exp_mem_total = SM_DECLARE_COMMENT({
	.ui_name	= "Memory-Z Summary",
	.ui_helptext	= "Total installed DDR5 capacity, trained speed, channel mode, and VDD.",
}, WITH_CALLBACK(ms7d98_explorer_mem_summary_cb));

static const struct sm_object exp_dimm_a1 = SM_DECLARE_COMMENT({
	.ui_name	= "DIMMA1",
	.ui_helptext	= "Channel 0 DIMM 0 (SMBus 0x50) module details.",
}, WITH_CALLBACK(ms7d98_explorer_dimm_a1_cb));

static const struct sm_object exp_dimm_a2 = SM_DECLARE_COMMENT({
	.ui_name	= "DIMMA2",
	.ui_helptext	= "Channel 0 DIMM 1 (SMBus 0x51, primary Channel A slot) module details.",
}, WITH_CALLBACK(ms7d98_explorer_dimm_a2_cb));

static const struct sm_object exp_dimm_b1 = SM_DECLARE_COMMENT({
	.ui_name	= "DIMMB1",
	.ui_helptext	= "Channel 1 DIMM 0 (SMBus 0x52) module details.",
}, WITH_CALLBACK(ms7d98_explorer_dimm_b1_cb));

static const struct sm_object exp_dimm_b2 = SM_DECLARE_COMMENT({
	.ui_name	= "DIMMB2",
	.ui_helptext	= "Channel 1 DIMM 1 (SMBus 0x53, primary Channel B slot) module details.",
}, WITH_CALLBACK(ms7d98_explorer_dimm_b2_cb));

static const struct sm_object exp_dram_rgb = SM_DECLARE_COMMENT({
	.ui_name	= "DRAM RGB Lighting",
	.ui_helptext	= "Detected SMBus DDR5 RGB LED controllers (0x70..0x77, e.g. G.Skill Trident Z5 / ENE 6K5830).",
}, WITH_CALLBACK(ms7d98_explorer_dram_rgb_cb));

static const struct sm_object exp_pcie1 = SM_DECLARE_COMMENT({
	.ui_name	= "PCI_E1 Slot",
	.ui_helptext	= "CPU primary x16 PCIe slot (00:01.0) negotiated link speed/width and device.",
}, WITH_CALLBACK(ms7d98_explorer_pcie1_cb));

static const struct sm_object exp_m2 = SM_DECLARE_COMMENT({
	.ui_name	= "M.2 NVMe Slots",
	.ui_helptext	= "M2_1 (CPU 00:06.0 Gen4 x4) and M2_2 (PCH RP25 Gen4 x4) link status.",
}, WITH_CALLBACK(ms7d98_explorer_m2_nvme_cb));

static const struct sm_object exp_pch_slots = SM_DECLARE_COMMENT({
	.ui_name	= "PCH Expansion Slots",
	.ui_helptext	= "PCI_E3 (PCH RP5 Gen4 x4) and PCI_E2/E4/E5 (Gen4 x1) occupancy and link speed.",
}, WITH_CALLBACK(ms7d98_explorer_pch_slots_cb));

static const struct sm_object exp_onboard = SM_DECLARE_COMMENT({
	.ui_name	= "Onboard Controllers",
	.ui_helptext	= "Realtek RTL8125 2.5GbE, M2_3 RTL8852CE Wi-Fi 6E, ALC897 Audio, and VMD status.",
}, WITH_CALLBACK(ms7d98_explorer_onboard_cb));

static const struct sm_object exp_sata = SM_DECLARE_COMMENT({
	.ui_name	= "SATA5..SATA8 Ports",
	.ui_helptext	= "Live AHCI SATA link speed on physical board connectors SATA5..SATA8.",
}, WITH_CALLBACK(ms7d98_explorer_sata_cb));

static struct sm_obj_form board_explorer = {
	.ui_name = "Board Explorer & Memory-Z",
	.obj_list = (const struct sm_object *[]) {
		&exp_cpu,
		&exp_power,
		&exp_mem_total,
		&exp_dimm_a1,
		&exp_dimm_a2,
		&exp_dimm_b1,
		&exp_dimm_b2,
		&exp_dram_rgb,
		&exp_pcie1,
		&exp_m2,
		&exp_pch_slots,
		&exp_onboard,
		&exp_sata,
		NULL
	},
};

/* =========================================================================
 * 2. Hardware Monitor & Smart Fan IV Custom Curve Editor
 * ========================================================================= */
static const struct sm_object hwm_cpu_temp = SM_DECLARE_COMMENT({
	.ui_name	= "CPU Temperature",
	.ui_helptext	= "Live CPU Package Digital Thermal Sensor (DTS) and NCT6687D PECI reading.",
}, WITH_CALLBACK(ms7d98_hwmon_cpu_temp_cb));

static const struct sm_object hwm_board_temps = SM_DECLARE_COMMENT({
	.ui_name	= "Motherboard Temperatures",
	.ui_helptext	= "Live System, VRM/MOSFET, PCH Chipset, and Board Auxiliary thermistor readings.",
}, WITH_CALLBACK(ms7d98_hwmon_board_temps_cb));

static const struct sm_object hwm_ddr5_temps = SM_DECLARE_COMMENT({
	.ui_name	= "DDR5 DIMM Temperatures",
	.ui_helptext	= "Live JEDEC SPD5118 on-DIMM thermal sensor readings (0.25 C precision) over PCH SMBus 0x50..0x53.",
}, WITH_CALLBACK(ms7d98_hwmon_ddr5_temps_cb));

static const struct sm_object hwm_volt_core = SM_DECLARE_COMMENT({
	.ui_name	= "Core & DRAM Voltages",
	.ui_helptext	= "Live CPU Core (Vcore), System Agent (VCCSA), and DDR5 DRAM VDD rails.",
}, WITH_CALLBACK(ms7d98_hwmon_volt_core_cb));

static const struct sm_object hwm_volt_psu = SM_DECLARE_COMMENT({
	.ui_name	= "PSU Supply Voltages",
	.ui_helptext	= "Live ATX +12V, +5V, and +3.3V (VCC) supply rails measured by NCT6687D-W.",
}, WITH_CALLBACK(ms7d98_hwmon_volt_psu_cb));

static const struct sm_object hwm_fan_cpu = SM_DECLARE_COMMENT({
	.ui_name	= "CPU & Pump Tachometers",
	.ui_helptext	= "Live tachometer RPM and PWM duty cycle on CPU_FAN1 and PUMP_FAN1.",
}, WITH_CALLBACK(ms7d98_hwmon_fan_cpu_pump_cb));

static const struct sm_object hwm_fan_sys13 = SM_DECLARE_COMMENT({
	.ui_name	= "SYS_FAN1..3 Tachometers",
	.ui_helptext	= "Live tachometer RPM and PWM duty cycle on SYS_FAN1, SYS_FAN2, and SYS_FAN3.",
}, WITH_CALLBACK(ms7d98_hwmon_fan_sys1_3_cb));

static const struct sm_object hwm_fan_sys45 = SM_DECLARE_COMMENT({
	.ui_name	= "SYS_FAN4..5 Tachometers",
	.ui_helptext	= "Live tachometer RPM and PWM duty cycle on SYS_FAN4 and SYS_FAN5.",
}, WITH_CALLBACK(ms7d98_hwmon_fan_sys4_5_cb));

static const struct sm_object fan_profile = SM_DECLARE_ENUM({
	.opt_name	= "fan_profile",
	.ui_name	= "Hardware Smart Fan IV Profile",
	.ui_helptext	= "Selects the Nuvoton NCT6687D-W autonomous PWM temperature curve"
			  " across CPU_FAN1, PUMP_FAN1, and SYS_FAN1..5, or unlocks a"
			  " user-editable 4-point custom fan curve.",
	.default_value	= MS7D98_FAN_DEFAULT,
	.values		= (const struct sm_enum_value[]) {
		{ "MSI Default Curve (Balanced)", MS7D98_FAN_DEFAULT },
		{ "Silent Curve", MS7D98_FAN_SILENT },
		{ "Performance / Cool Curve", MS7D98_FAN_PERFORMANCE },
		{ "Full Speed (100% PWM)", MS7D98_FAN_FULL_SPEED },
		{ "Custom 4-Point Smart Fan IV Curve", MS7D98_FAN_CUSTOM },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object fan_p1_temp = SM_DECLARE_NUMBER({
	.opt_name	= "fan_p1_temp",
	.ui_name	= "Custom Point 1 Temperature (C)",
	.ui_helptext	= "Idle control point temperature (20 - 70 C).",
	.default_value	= 40,
	.min		= 20,
	.max		= 70,
	.step		= 1,
}, WITH_DEP_VALUES(&fan_profile, MS7D98_FAN_CUSTOM));

static const struct sm_object fan_p1_pwm = SM_DECLARE_NUMBER({
	.opt_name	= "fan_p1_pwm",
	.ui_name	= "Custom Point 1 PWM Duty (%)",
	.ui_helptext	= "Fan PWM duty at Point 1 (0 - 100%).",
	.default_value	= 25,
	.min		= 0,
	.max		= 100,
	.step		= 1,
}, WITH_DEP_VALUES(&fan_profile, MS7D98_FAN_CUSTOM));

static const struct sm_object fan_p2_temp = SM_DECLARE_NUMBER({
	.opt_name	= "fan_p2_temp",
	.ui_name	= "Custom Point 2 Temperature (C)",
	.ui_helptext	= "Light-load control point temperature (30 - 85 C).",
	.default_value	= 55,
	.min		= 30,
	.max		= 85,
	.step		= 1,
}, WITH_DEP_VALUES(&fan_profile, MS7D98_FAN_CUSTOM));

static const struct sm_object fan_p2_pwm = SM_DECLARE_NUMBER({
	.opt_name	= "fan_p2_pwm",
	.ui_name	= "Custom Point 2 PWM Duty (%)",
	.ui_helptext	= "Fan PWM duty at Point 2 (10 - 100%).",
	.default_value	= 45,
	.min		= 10,
	.max		= 100,
	.step		= 1,
}, WITH_DEP_VALUES(&fan_profile, MS7D98_FAN_CUSTOM));

static const struct sm_object fan_p3_temp = SM_DECLARE_NUMBER({
	.opt_name	= "fan_p3_temp",
	.ui_name	= "Custom Point 3 Temperature (C)",
	.ui_helptext	= "Medium-load control point temperature (40 - 95 C).",
	.default_value	= 70,
	.min		= 40,
	.max		= 95,
	.step		= 1,
}, WITH_DEP_VALUES(&fan_profile, MS7D98_FAN_CUSTOM));

static const struct sm_object fan_p3_pwm = SM_DECLARE_NUMBER({
	.opt_name	= "fan_p3_pwm",
	.ui_name	= "Custom Point 3 PWM Duty (%)",
	.ui_helptext	= "Fan PWM duty at Point 3 (20 - 100%).",
	.default_value	= 70,
	.min		= 20,
	.max		= 100,
	.step		= 1,
}, WITH_DEP_VALUES(&fan_profile, MS7D98_FAN_CUSTOM));

static const struct sm_object fan_p4_temp = SM_DECLARE_NUMBER({
	.opt_name	= "fan_p4_temp",
	.ui_name	= "Custom Point 4 Temperature (C)",
	.ui_helptext	= "High-load control point temperature (50 - 100 C; >= 95 C auto-ramps to 100%).",
	.default_value	= 85,
	.min		= 50,
	.max		= 100,
	.step		= 1,
}, WITH_DEP_VALUES(&fan_profile, MS7D98_FAN_CUSTOM));

static const struct sm_object fan_p4_pwm = SM_DECLARE_NUMBER({
	.opt_name	= "fan_p4_pwm",
	.ui_name	= "Custom Point 4 PWM Duty (%)",
	.ui_helptext	= "Fan PWM duty at Point 4 (50 - 100%).",
	.default_value	= 100,
	.min		= 50,
	.max		= 100,
	.step		= 1,
}, WITH_DEP_VALUES(&fan_profile, MS7D98_FAN_CUSTOM));

static const struct sm_object pump_custom_pwm = SM_DECLARE_NUMBER({
	.opt_name	= "pump_custom_pwm",
	.ui_name	= "PUMP_FAN1 Steady PWM Duty (%)",
	.ui_helptext	= "Minimum steady PWM duty for AIO/custom-loop pumps on PUMP_FAN1 (40 - 100%).",
	.default_value	= 100,
	.min		= 40,
	.max		= 100,
	.step		= 5,
}, WITH_DEP_VALUES(&fan_profile, MS7D98_FAN_CUSTOM));

static const struct sm_object fan_step_time = SM_DECLARE_NUMBER({
	.opt_name	= "fan_step_time",
	.ui_name	= "Fan Step-Up / Step-Down Smoothing (1 - 10)",
	.ui_helptext	= "NCT6687D ramp hysteresis interval (1 = fastest response, 5 = smooth acoustic ramp).",
	.default_value	= 1,
	.min		= 1,
	.max		= 10,
	.step		= 1,
});

static struct sm_obj_form hardware_monitor = {
	.ui_name = "Hardware Monitor",
	.obj_list = (const struct sm_object *[]) {
		&hwm_cpu_temp,
		&hwm_board_temps,
		&hwm_ddr5_temps,
		&hwm_volt_core,
		&hwm_volt_psu,
		&hwm_fan_cpu,
		&hwm_fan_sys13,
		&hwm_fan_sys45,
		&fan_profile,
		&fan_p1_temp,
		&fan_p1_pwm,
		&fan_p2_temp,
		&fan_p2_pwm,
		&fan_p3_temp,
		&fan_p3_pwm,
		&fan_p4_temp,
		&fan_p4_pwm,
		&pump_custom_pwm,
		&fan_step_time,
		NULL
	},
};

/* =========================================================================
 * 3. Performance, CPU Lite Load Undervolting, & Fine-Grained CPU Controls
 * ========================================================================= */
static void oc_watchdog_status_update(struct sm_object *new)
{
	if (mem_recovery_level() != MEM_LEVEL_USER)
		new->sm_comment.ui_name =
			"Watchdog Status: RECOVERY ACTIVE (Custom CPU Lite Load / Undervolt bypassed)";
	else
		new->sm_comment.ui_name =
			"Watchdog Status: Normal (2-boot automatic CMOS fallback armed)";
}

static const struct sm_object oc_watchdog_status = SM_DECLARE_COMMENT({
	.ui_name	= "Watchdog Status",
	.ui_helptext	= "If an aggressive undervolt or core setting fails twice before UEFI handoff,"
			  " Intel safe defaults are restored automatically until you adjust a setting.",
}, WITH_CALLBACK(oc_watchdog_status_update));

static const struct sm_object cpu_cooler_profile = SM_DECLARE_ENUM({
	.opt_name	= "cpu_cooler_profile",
	.ui_name	= "CPU Cooler Tuning",
	.ui_helptext	= "Boxed Cooler enforces Intel default SKU PL1/PL2 (65 W / 219 W on i7-14700F);"
			  " Tower Air raises sustained PL1/PL2 to 253 W (307 A IccMax); Water Cooler"
			  " unlocks up to 4095 W; Custom allows manual PL1/PL2 wattage.",
	.default_value	= MS7D98_COOLER_INTEL_DEFAULT,
	.values		= (const struct sm_enum_value[]) {
		{ "Boxed Cooler (Intel Default PL1/PL2)", MS7D98_COOLER_INTEL_DEFAULT },
		{ "Tower Air Cooler (MSI Performance 253 W)", MS7D98_COOLER_TOWER_AIR },
		{ "Water Cooler (MSI Unlimited 4095 W)", MS7D98_COOLER_WATER },
		{ "Custom PL1 / PL2 Watts", MS7D98_COOLER_CUSTOM },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object custom_pl1_watts = SM_DECLARE_NUMBER({
	.opt_name	= "custom_pl1_watts",
	.ui_name	= "Custom CPU Power Limit 1 (0 = SKU Default)",
	.ui_helptext	= "Long-duration CPU package power limit in Watts (35 - 4095, 0 = SKU Default).",
	.default_value	= 0,
	.min		= 0,
	.max		= 4095,
	.step		= 1,
}, WITH_DEP_VALUES(&cpu_cooler_profile, MS7D98_COOLER_CUSTOM));

static const struct sm_object custom_pl2_watts = SM_DECLARE_NUMBER({
	.opt_name	= "custom_pl2_watts",
	.ui_name	= "Custom CPU Power Limit 2 (0 = SKU Default)",
	.ui_helptext	= "Short-duration CPU turbo power limit in Watts (35 - 4095, 0 = SKU Default).",
	.default_value	= 0,
	.min		= 0,
	.max		= 4095,
	.step		= 1,
}, WITH_DEP_VALUES(&cpu_cooler_profile, MS7D98_COOLER_CUSTOM));

static const struct sm_object cpu_lite_load = SM_DECLARE_ENUM({
	.opt_name	= "cpu_lite_load",
	.ui_name	= "CPU Lite Load (AC/DC VRM Loadline)",
	.ui_helptext	= "MSI's signature LGA1700 temperature & Vcore tuning control. Lower modes"
			  " reduce AC Loadline (undervolting Vcore while keeping DC Loadline matched"
			  " to the Richtek RT3628AE 1.10 mOhm VRM for accurate wattage telemetry)."
			  " Protected by the 2-boot CMOS watchdog.",
	.default_value	= MS7D98_LITE_LOAD_AUTO,
	.values		= (const struct sm_enum_value[]) {
		{ "Auto (Intel SKU Default)", 0 },
		{ "Mode 1  (AC 0.10 / DC 1.10 mOhm - Extreme UV)", 1 },
		{ "Mode 2  (AC 0.20 / DC 1.10 mOhm)", 2 },
		{ "Mode 3  (AC 0.30 / DC 1.10 mOhm)", 3 },
		{ "Mode 4  (AC 0.40 / DC 1.10 mOhm)", 4 },
		{ "Mode 5  (AC 0.50 / DC 1.10 mOhm)", 5 },
		{ "Mode 6  (AC 0.60 / DC 1.10 mOhm)", 6 },
		{ "Mode 7  (AC 0.70 / DC 1.10 mOhm)", 7 },
		{ "Mode 8  (AC 0.80 / DC 1.10 mOhm)", 8 },
		{ "Mode 9  (AC 0.85 / DC 1.10 mOhm - Typical Sweet Spot)", 9 },
		{ "Mode 10 (AC 0.90 / DC 1.10 mOhm)", 10 },
		{ "Mode 11 (AC 1.00 / DC 1.10 mOhm)", 11 },
		{ "Mode 12 (AC 1.10 / DC 1.10 mOhm - Intel 65W/125W Spec)", 12 },
		{ "Mode 13 (AC 1.20 / DC 1.20 mOhm)", 13 },
		{ "Mode 14 (AC 1.30 / DC 1.30 mOhm)", 14 },
		{ "Mode 15 (AC 1.40 / DC 1.40 mOhm)", 15 },
		{ "Mode 16 (AC 1.50 / DC 1.50 mOhm)", 16 },
		{ "Mode 17 (AC 1.60 / DC 1.60 mOhm)", 17 },
		{ "Mode 18 (AC 1.70 / DC 1.70 mOhm - Intel 35W Spec)", 18 },
		{ "Custom Manual AC / DC Loadline", MS7D98_LITE_LOAD_CUSTOM },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object cpu_ac_loadline = SM_DECLARE_NUMBER({
	.opt_name	= "cpu_ac_loadline",
	.ui_name	= "Custom IA AC Loadline (1/100 mOhm, 110 = 1.10 mOhm)",
	.ui_helptext	= "Manual IA AC loadline in 0.01 mOhm units (10 - 250, 0 = SKU Default).",
	.default_value	= 110,
	.min		= 0,
	.max		= 250,
	.step		= 5,
}, WITH_DEP_VALUES(&cpu_lite_load, MS7D98_LITE_LOAD_CUSTOM));

static const struct sm_object cpu_dc_loadline = SM_DECLARE_NUMBER({
	.opt_name	= "cpu_dc_loadline",
	.ui_name	= "Custom IA DC Loadline (1/100 mOhm, 110 = 1.10 mOhm)",
	.ui_helptext	= "Manual IA DC loadline in 0.01 mOhm units (10 - 250, 0 = SKU Default).",
	.default_value	= 110,
	.min		= 0,
	.max		= 250,
	.step		= 5,
}, WITH_DEP_VALUES(&cpu_lite_load, MS7D98_LITE_LOAD_CUSTOM));

static const struct sm_object cpu_ia_cep = SM_DECLARE_ENUM({
	.opt_name	= "cpu_ia_cep",
	.ui_name	= "IA CEP (Current Excursion Protection)",
	.ui_helptext	= "Disable IA CEP on supported CPUs if low CPU Lite Load modes trigger"
			  " clock-stretching under heavy all-core loads.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Auto (Intel Default)", 0 },
		{ "Enabled", 1 },
		{ "Disabled (Prevent Undervolt Clock Stretching)", 2 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object cpu_uvp = SM_DECLARE_BOOL({
	.opt_name	= "cpu_uvp",
	.ui_name	= "CPU UnderVolt Protection (UVP)",
	.ui_helptext	= "When enabled (Intel default), blocks negative VF voltage offsets."
			  " Disable to allow VF curve undervolting on unlocked/supported CPUs.",
	.default_value	= true,
});

static const struct sm_object cpu_vcore_offset = SM_DECLARE_ENUM({
	.opt_name	= "cpu_vcore_offset",
	.ui_name	= "CPU Core / E-Core VF Voltage Offset",
	.ui_helptext	= "Applies a global P-core & E-core VF voltage offset on unlocked CPUs."
			  " For locked non-K B760 CPUs (e.g. i7-14700F), use CPU Lite Load above.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Auto (0 mV)", 0 },
		{ "-25 mV", 1 },
		{ "-50 mV", 2 },
		{ "-75 mV", 3 },
		{ "-100 mV", 4 },
		{ "-125 mV", 5 },
		{ "-150 mV", 6 },
		{ "+25 mV", 7 },
		{ "+50 mV", 8 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object cpu_vr_vlimit_mv = SM_DECLARE_ENUM({
	.opt_name	= "cpu_vr_vlimit_mv",
	.ui_name	= "CPU VR Max Voltage Limit (Silicon Safeguard)",
	.ui_helptext	= "Programs PCODE VrVoltageLimit on the IA rail to cap peak single-core"
			  " VID requests and protect 13th/14th-Gen Raptor Lake silicon longevity.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Auto (Intel Microcode Default)", 0 },
		{ "1.350 V (1350 mV)", 1350 },
		{ "1.400 V (1400 mV - Recommended Cap)", 1400 },
		{ "1.450 V (1450 mV)", 1450 },
		{ "1.500 V (1500 mV)", 1500 },
		{ "1.550 V (1550 mV)", 1550 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object vr_acoustic_mode = SM_DECLARE_ENUM({
	.opt_name	= "vr_acoustic_mode",
	.ui_name	= "VR Acoustic Noise Mitigation (Coil Whine)",
	.ui_helptext	= "Softens deep package C-state VRM voltage slew transitions to reduce"
			  " audible VRM inductor whine during idle/light loads.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Disabled (Default)", 0 },
		{ "Enabled (Fast/2 Slew Rate)", 1 },
		{ "Enabled (Fast/4 Slew Rate)", 2 },
		{ "Enabled (Fast/8 Slew Rate)", 3 },
		{ "Enabled (Fast/16 Max Quiet)", 4 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object active_p_cores = SM_DECLARE_ENUM({
	.opt_name	= "active_p_cores",
	.ui_name	= "Active Performance Cores (P-Cores)",
	.ui_helptext	= "Number of enabled Performance cores (at least 1 P-core is always kept active).",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "All P-Cores (Default)", 0 },
		{ "7 P-Cores", 7 },
		{ "6 P-Cores", 6 },
		{ "4 P-Cores", 4 },
		{ "2 P-Cores", 2 },
		{ "1 P-Core", 1 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object active_e_cores = SM_DECLARE_ENUM({
	.opt_name	= "active_e_cores",
	.ui_name	= "Active Efficient Cores (E-Cores)",
	.ui_helptext	= "Number of enabled Efficient Atom cores. Select 0 to run in pure"
			  " homogeneous P-core mode (MSI Legacy Game Compatibility Mode / AVX-512 / RT pinning).",
	.default_value	= 0xff,
	.values		= (const struct sm_enum_value[]) {
		{ "All E-Cores (Default)", 0xff },
		{ "8 E-Cores", 8 },
		{ "4 E-Cores", 4 },
		{ "2 E-Cores", 2 },
		{ "1 E-Core", 1 },
		{ "0 (Disable All E-Cores / Legacy Game Mode)", 0 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object pcore_max_ratio = SM_DECLARE_NUMBER({
	.opt_name	= "pcore_max_ratio",
	.ui_name	= "P-Core Max Turbo Ratio Limit (0 = Auto)",
	.ui_helptext	= "Caps or overrides maximum P-core Turbo multiplier in 100 MHz steps"
			  " (30 - 62, 0 = Auto). Lowering works on all CPUs (e.g. 50 = 5.0 GHz cap"
			  " on i7-14700F for cool/quiet operation); raising above fused max applies"
			  " on unlocked -K CPUs. Protected by the 2-boot CMOS watchdog.",
	.default_value	= 0,
	.min		= 0,
	.max		= 62,
	.step		= 1,
});

static const struct sm_object ecore_max_ratio = SM_DECLARE_NUMBER({
	.opt_name	= "ecore_max_ratio",
	.ui_name	= "E-Core Max Turbo Ratio Limit (0 = Auto)",
	.ui_helptext	= "Caps or overrides maximum E-core Turbo multiplier in 100 MHz steps"
			  " (24 - 48, 0 = Auto, e.g. 38 = 3.8 GHz cap). Protected by the 2-boot"
			  " CMOS watchdog.",
	.default_value	= 0,
	.min		= 0,
	.max		= 48,
	.step		= 1,
});

static const struct sm_object ring_down_bin = SM_DECLARE_BOOL({
	.opt_name	= "ring_down_bin",
	.ui_name	= "Ring / LLC Cache Auto Down-Bin",
	.ui_helptext	= "Ensure Uncore Ring / L3 Cache ratio automatically steps below P-core"
			  " ratio for stability (Intel & MSI Default: Enabled).",
	.default_value	= true,
});

static const struct sm_object max_ring_ratio = SM_DECLARE_NUMBER({
	.opt_name	= "max_ring_ratio",
	.ui_name	= "Max Ring / LLC Cache Ratio Limit (0 = Auto)",
	.ui_helptext	= "Optional ceiling on Uncore Ring / L3 Cache multiplier in 100 MHz steps"
			  " (30 - 54, 0 = Auto). Protected by the 2-boot CMOS watchdog.",
	.default_value	= 0,
	.min		= 0,
	.max		= 54,
	.step		= 1,
});

static const struct sm_object turbo_mode = SM_DECLARE_BOOL({
	.opt_name	= "turbo_mode",
	.ui_name	= "Intel Turbo Boost Technology",
	.ui_helptext	= "Allow CPU cores to boost above base frequency within thermal and PL1/PL2 limits.",
	.default_value	= true,
});

static const struct sm_object itbm_enable = SM_DECLARE_BOOL({
	.opt_name	= "itbm_enable",
	.ui_name	= "Intel Turbo Boost Max Technology 3.0 (ITBM)",
	.ui_helptext	= "Allow favored P-cores to boost to peak 1-2 core frequencies. Disable"
			  " for uniform all-core boost behavior without single-core VID spikes.",
	.default_value	= true,
}, WITH_DEP_VALUES(&turbo_mode, 1));

static const struct sm_object tvb_ratio_clipping = SM_DECLARE_BOOL({
	.opt_name	= "tvb_ratio_clipping",
	.ui_name	= "Thermal Velocity Boost (TVB) Ratio Clipping",
	.ui_helptext	= "Automatically clip peak turbo bins above high package temperature thresholds"
			  " on TVB-capable processors.",
	.default_value	= false,
}, WITH_DEP_VALUES(&turbo_mode, 1));

static const struct sm_object tvb_voltage_opt = SM_DECLARE_BOOL({
	.opt_name	= "tvb_voltage_opt",
	.ui_name	= "Thermal Velocity Boost (TVB) Voltage Optimization",
	.ui_helptext	= "Scale Vcore guardband dynamically with CPU temperature (Intel Default: Enabled).",
	.default_value	= true,
});

static const struct sm_object avx_enable = SM_DECLARE_BOOL({
	.opt_name	= "avx_enable",
	.ui_name	= "Intel AVX / AVX2 Instructions (Pure P-Core Mode)",
	.ui_helptext	= "Enable or disable AVX/AVX2 vector instructions (Intel hardware only"
			  " permits disabling AVX when Active E-Cores is set to 0).",
	.default_value	= true,
}, WITH_DEP_VALUES(&active_e_cores, 0));

static const struct sm_object avx2_ratio_offset = SM_DECLARE_NUMBER({
	.opt_name	= "avx2_ratio_offset",
	.ui_name	= "AVX2 Negative Ratio Offset (0 = None)",
	.ui_helptext	= "Down-bin CPU multiplier by 0 - 15x (0 - 1500 MHz) during heavy AVX2"
			  " vector workloads to reduce peak current and heat. Protected by the"
			  " 2-boot CMOS watchdog.",
	.default_value	= 0,
	.min		= 0,
	.max		= 15,
	.step		= 1,
});

static const struct sm_object hw_prefetcher = SM_DECLARE_BOOL({
	.opt_name	= "hw_prefetcher",
	.ui_name	= "CPU L2 Hardware Prefetcher (Streamer)",
	.ui_helptext	= "Prefetch sequential streams of instructions and data into L2 cache"
			  " (MSR 0x1A4 bit 0). Keep Enabled unless tuning deterministic RT workloads.",
	.default_value	= true,
});

static const struct sm_object adj_cache_prefetch = SM_DECLARE_BOOL({
	.opt_name	= "adj_cache_prefetch",
	.ui_name	= "CPU Adjacent Cache Line Prefetch",
	.ui_helptext	= "Fetch the paired 64-byte cache line forming a 128-byte sector on cache"
			  " misses (MSR 0x1A4 bit 1). Disable only for sparse random-access workloads.",
	.default_value	= true,
});

static const struct sm_object energy_efficient_turbo = SM_DECLARE_BOOL({
	.opt_name	= "energy_efficient_turbo",
	.ui_name	= "Energy Efficient Turbo & Race To Halt",
	.ui_helptext	= "Opportunistically balance P-core boost voltage/frequency for efficiency."
			  " Disable for deterministic maximum turbo ramp response.",
	.default_value	= true,
});

static const struct sm_object eist_hwp = SM_DECLARE_BOOL({
	.opt_name	= "eist_hwp",
	.ui_name	= "Intel SpeedStep (EIST) & Speed Shift (HWP)",
	.ui_helptext	= "Enable hardware-autonomous P-state frequency and voltage scaling.",
	.default_value	= true,
});

static const struct sm_object cpu_cstates = SM_DECLARE_BOOL({
	.opt_name	= "cpu_cstates",
	.ui_name	= "CPU C-States (Idle Power Saving)",
	.ui_helptext	= "Allow idle CPU cores to enter low-power halt states. Disable for ultra-low"
			  " deterministic wakeup latency.",
	.default_value	= true,
});

static const struct sm_object cpu_c1e = SM_DECLARE_BOOL({
	.opt_name	= "cpu_c1e",
	.ui_name	= "Enhanced Halt State (C1E)",
	.ui_helptext	= "Drop CPU frequency and voltage to minimum when halted in C1.",
	.default_value	= true,
}, WITH_DEP_VALUES(&cpu_cstates, 1));

static const struct sm_object pkg_cstate_limit = SM_DECLARE_ENUM({
	.opt_name	= "pkg_cstate_limit",
	.ui_name	= "Package C-State Limit",
	.ui_helptext	= "Deepest idle C-state allowed for the CPU package.",
	.default_value	= 0xfe,
	.values		= (const struct sm_enum_value[]) {
		{ "Default (C8 Desktop)", 0xfe },
		{ "Auto (CPU Max)", 255 },
		{ "C0 / C1 (No Deep Package Sleep)", 0 },
		{ "C2", 1 },
		{ "C6", 3 },
		{ "C8", 6 },
		{ "C10", 8 },
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&cpu_cstates, 1));

static const struct sm_object cpu_max_temp_c = SM_DECLARE_ENUM({
	.opt_name	= "cpu_max_temp_c",
	.ui_name	= "CPU Max Temperature Limit (TCC Offset)",
	.ui_helptext	= "Lowers the hardware thermal throttling target below 100 C via"
			  " TccActivationOffset and MSR_TEMPERATURE_TARGET.",
	.default_value	= 100,
	.values		= (const struct sm_enum_value[]) {
		{ "100 C (Intel TjMax Default)", 100 },
		{ "95 C", 95 },
		{ "90 C", 90 },
		{ "85 C (Cool & Quiet)", 85 },
		{ "80 C", 80 },
		{ "75 C", 75 },
		{ "70 C", 70 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object pcie_aspm_mode = SM_DECLARE_ENUM({
	.opt_name	= "pcie_aspm_mode",
	.ui_name	= "PCIe Active State Power Management (ASPM)",
	.ui_helptext	= "Optional in-band L0s/L1 link power saving. Disabled by default matching"
			  " OEM MSI BIOS for maximum discrete GPU & NVMe compatibility (L1.1/L1.2"
			  " substates stay off because board PCIe clocks are free-running).",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Disabled (MSI Default)", 0 },
		{ "L0s", 1 },
		{ "L1", 2 },
		{ "L0s + L1", 3 },
		SM_ENUM_VALUE_END
	},
});

static void peg_status_update(struct sm_object *new)
{
	switch (peg_gen5_status()) {
	case PEG_STATUS_FALLBACK_BOOT:
		new->sm_comment.ui_name = "PCI_E1: FELL BACK to Gen4, boots with Gen5 did not finish";
		break;
	case PEG_STATUS_FALLBACK_LINK:
		new->sm_comment.ui_name = "PCI_E1: FELL BACK to Gen4, link failed at Gen5";
		break;
	default:
		new->sm_comment.ui_name = "PCI_E1: using the setting below";
		break;
	}
}

static const struct sm_object peg_status = SM_DECLARE_COMMENT({
	.ui_name	= "PCI_E1",
	.ui_helptext	= "After a fallback, Gen5 is tried again once the option below was"
			  " turned off for one boot and on again.",
}, WITH_CALLBACK(peg_status_update));

static const struct sm_object peg_gen5 = SM_DECLARE_ENUM({
	.opt_name	= "peg_gen5",
	.ui_name	= "PCI_E1 (x16 Slot) Maximum Speed",
	.ui_helptext	= "The board is built for Gen4 in this slot. Gen5 is outside of what"
			  " the vendor supports and may be unstable. If the system does not"
			  " boot or the link fails with Gen5, Gen4 is used again automatically.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Gen4 (Default)", 0 },
		{ "Gen5, fall back to Gen4", 1 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object rebar_mode = SM_DECLARE_ENUM({
	.opt_name	= "rebar_mode",
	.ui_name	= "PCIe Resizable BAR (Re-Size BAR Support)",
	.ui_helptext	= "Allow discrete GPUs to map full VRAM Above-4G (8 - 32 GiB) instead"
			  " of a legacy 256 MiB window. Disable only for legacy OS/GPU compatibility.",
	.default_value	= MS7D98_REBAR_AUTO_32G,
	.values		= (const struct sm_enum_value[]) {
		{ "Enabled - Auto (Up to 32 GiB, Default)", MS7D98_REBAR_AUTO_32G },
		{ "Enabled - Cap at 16 GiB", MS7D98_REBAR_CAP_16G },
		{ "Enabled - Cap at 8 GiB", MS7D98_REBAR_CAP_8G },
		{ "Disabled (Legacy 256 MiB BAR)", MS7D98_REBAR_DISABLED },
		SM_ENUM_VALUE_END
	},
});

#define MS7D98_PCIE_GEN4_SPEED_VALUES \
	{ "Auto (PCIe Gen4 16 GT/s, Default)", 0 }, \
	{ "Gen4 (16 GT/s)", 4 }, \
	{ "Gen3 (8 GT/s - Riser Cable Safe)", 3 }, \
	{ "Gen2 (5 GT/s)", 2 }, \
	{ "Gen1 (2.5 GT/s)", 1 }

static const struct sm_object pci_e3_speed = SM_DECLARE_ENUM({
	.opt_name	= "pci_e3_speed",
	.ui_name	= "PCI_E3 (PCH x4 Expansion Slot) Max Speed",
	.ui_helptext	= "Cap link speed on the secondary full-length PCI_E3 x4 slot (PCH RP5)."
			  " Set Gen3 if using an unshielded PCIe riser cable.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		MS7D98_PCIE_GEN4_SPEED_VALUES,
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object m2_1_speed = SM_DECLARE_ENUM({
	.opt_name	= "m2_1_speed",
	.ui_name	= "M2_1 (CPU NVMe Slot) Max Speed",
	.ui_helptext	= "Cap link speed on the primary CPU-attached M2_1 NVMe slot (00:06.0).",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		MS7D98_PCIE_GEN4_SPEED_VALUES,
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object m2_2_speed = SM_DECLARE_ENUM({
	.opt_name	= "m2_2_speed",
	.ui_name	= "M2_2 (PCH NVMe Slot) Max Speed",
	.ui_helptext	= "Cap link speed on the secondary PCH-attached M2_2 NVMe slot (PCH RP25).",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		MS7D98_PCIE_GEN4_SPEED_VALUES,
		SM_ENUM_VALUE_END
	},
});

static struct sm_obj_form performance = {
	.ui_name = "Performance",
	.obj_list = (const struct sm_object *[]) {
		&oc_watchdog_status,
		&cpu_cooler_profile,
		&custom_pl1_watts,
		&custom_pl2_watts,
		&cpu_lite_load,
		&cpu_ac_loadline,
		&cpu_dc_loadline,
		&cpu_ia_cep,
		&cpu_uvp,
		&cpu_vcore_offset,
		&cpu_vr_vlimit_mv,
		&vr_acoustic_mode,
		&active_p_cores,
		&active_e_cores,
		&pcore_max_ratio,
		&ecore_max_ratio,
		&ring_down_bin,
		&max_ring_ratio,
		&hyper_threading,
		&turbo_mode,
		&itbm_enable,
		&tvb_ratio_clipping,
		&tvb_voltage_opt,
		&energy_efficient_turbo,
		&eist_hwp,
		&avx_enable,
		&avx2_ratio_offset,
		&hw_prefetcher,
		&adj_cache_prefetch,
		&cpu_cstates,
		&cpu_c1e,
		&pkg_cstate_limit,
		&cpu_max_temp_c,
		&rebar_mode,
		&pcie_aspm_mode,
		&pciexp_speed,
		&peg_status,
		&peg_gen5,
		&pci_e3_speed,
		&m2_1_speed,
		&m2_2_speed,
		NULL
	},
};

/* =========================================================================
 * 4. Memory, "Memory Try It!" DDR5 Presets, & Extended Sub-Timings
 * ========================================================================= */
static void mem_status_update(struct sm_object *new)
{
	switch (mem_recovery_level()) {
	case MEM_LEVEL_SAFE:
		new->sm_comment.ui_name = "Status: RECOVERY, running at up to 3600 MT/s";
		break;
	case MEM_LEVEL_LAST_RESORT:
		new->sm_comment.ui_name = "Status: RECOVERY, running at up to 3200 MT/s (Gear 4)";
		break;
	default:
		new->sm_comment.ui_name = "Status: using the settings below";
		break;
	}
}

static const struct sm_object mem_status = SM_DECLARE_COMMENT({
	.ui_name	= "Status",
	.ui_helptext	= "In recovery, the settings below failed or CMOS was cleared."
			  " They are ignored until one of them is changed.",
}, WITH_CALLBACK(mem_status_update));

static const struct sm_object mem_try_it = SM_DECLARE_ENUM({
	.opt_name	= "mem_try_it",
	.ui_name	= "Memory Try It! (One-Click DDR5 Preset)",
	.ui_helptext	= "MSI-style one-click DDR5 frequency, primary timing, and VDD/VDDQ presets."
			  " Automatically falls back to safe DDR5-3600 if training fails twice.",
	.default_value	= MS7D98_TRY_IT_DISABLED,
	.values		= (const struct sm_enum_value[]) {
		{ "Disabled (Use Memory Profile Below)", MS7D98_TRY_IT_DISABLED },
		{ "DDR5-4800 CL36-38-38-76 (1.15 V)", MS7D98_TRY_IT_4800_CL36 },
		{ "DDR5-4800 CL40-40-40-77 (1.10 V)", MS7D98_TRY_IT_4800_CL40 },
		{ "DDR5-5200 CL36-38-38-76 (1.25 V)", MS7D98_TRY_IT_5200_CL36 },
		{ "DDR5-5200 CL40-40-40-80 (1.20 V)", MS7D98_TRY_IT_5200_CL40 },
		{ "DDR5-5600 CL36-38-38-76 (1.25 V)", MS7D98_TRY_IT_5600_CL36 },
		{ "DDR5-5600 CL40-40-40-84 (1.25 V)", MS7D98_TRY_IT_5600_CL40 },
		{ "DDR5-6000 CL36-38-38-76 (1.35 V)", MS7D98_TRY_IT_6000_CL36 },
		{ "DDR5-6000 CL40-40-40-84 (1.35 V)", MS7D98_TRY_IT_6000_CL40 },
		{ "DDR5-6400 CL38-40-40-84 (1.40 V)", MS7D98_TRY_IT_6400_CL38 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object mem_profile = SM_DECLARE_ENUM({
	.opt_name	= "mem_profile",
	.ui_name	= "Memory Profile",
	.ui_helptext	= "JEDEC is the safe standard speed. XMP or Custom unlocks higher speeds and timings.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "JEDEC (Default)", 0 },
		{ "XMP Profile 1", 2 },
		{ "XMP Profile 2", 3 },
		{ "Custom Timings", 1 },
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mem_try_it, 0));

static const struct sm_object mem_max_freq = SM_DECLARE_ENUM({
	.opt_name	= "mem_max_freq",
	.ui_name	= "Memory Speed Limit",
	.ui_helptext	= "Upper frequency limit in MT/s.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Auto", 0 },
		{ "3200 MT/s", 3200 },
		{ "3600 MT/s", 3600 },
		{ "4000 MT/s", 4000 },
		{ "4400 MT/s", 4400 },
		{ "4800 MT/s", 4800 },
		{ "5200 MT/s", 5200 },
		{ "5600 MT/s", 5600 },
		{ "6000 MT/s", 6000 },
		{ "6400 MT/s", 6400 },
		{ "6800 MT/s", 6800 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object mem_sagv = SM_DECLARE_BOOL({
	.opt_name	= "mem_sagv",
	.ui_name	= "Dynamic Memory Speed (SaGv)",
	.ui_helptext	= "Lower the memory speed when idle to save power.",
	.default_value	= true,
});

static const struct sm_object mem_gear = SM_DECLARE_ENUM({
	.opt_name	= "mem_gear",
	.ui_name	= "Gear Ratio",
	.ui_helptext	= "Memory controller to memory clock ratio. Used with SaGv disabled only.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Auto", 0 },
		{ "Gear 2", 2 },
		{ "Gear 4", 4 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object mem_nmode = SM_DECLARE_ENUM({
	.opt_name	= "mem_nmode",
	.ui_name	= "Command Rate",
	.ui_helptext	= "2N is slower, but more stable for dual-DIMM DDR5 configurations.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Auto", 0 },
		{ "1N", 1 },
		{ "2N", 2 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object mem_safe_training = SM_DECLARE_BOOL({
	.opt_name	= "mem_safe_training",
	.ui_name	= "Conservative Training",
	.ui_helptext	= "Use safer training parameters. Helps with mixed or unstable modules.",
	.default_value	= false,
});

static const struct sm_object mem_no_power_down = SM_DECLARE_BOOL({
	.opt_name	= "mem_no_power_down",
	.ui_name	= "Disable Memory Power Down",
	.ui_helptext	= "Keep idle memory powered for lower access latency.",
	.default_value	= false,
});

static const struct sm_object mem_vdd_mv = SM_DECLARE_ENUM({
	.opt_name	= "mem_vdd_mv",
	.ui_name	= "Memory Voltage (VDD)",
	.ui_helptext	= "DDR5 PMIC VDD voltage (1.10 V JEDEC standard; 1.35-1.435 V XMP OC).",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Auto", 0 },
		{ "1.10 V", 1100 },
		{ "1.15 V", 1150 },
		{ "1.20 V", 1200 },
		{ "1.25 V", 1250 },
		{ "1.30 V", 1300 },
		{ "1.35 V", 1350 },
		{ "1.40 V", 1400 },
		{ "1.435 V", 1435 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object mem_vddq_mv = SM_DECLARE_ENUM({
	.opt_name	= "mem_vddq_mv",
	.ui_name	= "Memory I/O Voltage (VDDQ)",
	.ui_helptext	= "Auto follows VDD. Supports up to 1.435 V.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Auto", 0 },
		{ "1.10 V", 1100 },
		{ "1.15 V", 1150 },
		{ "1.20 V", 1200 },
		{ "1.25 V", 1250 },
		{ "1.30 V", 1300 },
		{ "1.35 V", 1350 },
		{ "1.40 V", 1400 },
		{ "1.435 V", 1435 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object mem_vpp_mv = SM_DECLARE_ENUM({
	.opt_name	= "mem_vpp_mv",
	.ui_name	= "Memory VPP Voltage",
	.ui_helptext	= "DDR5 wordline boost supply (1.80 V standard).",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Auto", 0 },
		{ "1.80 V", 1800 },
		{ "1.85 V", 1850 },
		{ "1.90 V", 1900 },
		{ "1.95 V", 1950 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object mem_tcl = SM_DECLARE_NUMBER({
	.opt_name	= "mem_tcl",
	.ui_name	= "tCL (0 = Auto)",
	.ui_helptext	= "CAS Latency (22 - 64, 0 = Auto). Used by Custom Timings.",
	.default_value	= 0,
	.min		= 0,
	.max		= 64,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_trcd_trp = SM_DECLARE_NUMBER({
	.opt_name	= "mem_trcd_trp",
	.ui_name	= "tRCD / tRP (0 = Auto)",
	.ui_helptext	= "RAS-to-CAS and Row Precharge delay (22 - 63, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 63,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_tras = SM_DECLARE_NUMBER({
	.opt_name	= "mem_tras",
	.ui_name	= "tRAS (0 = Auto)",
	.ui_helptext	= "Row Active Time (32 - 128, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 128,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_trfc = SM_DECLARE_NUMBER({
	.opt_name	= "mem_trfc",
	.ui_name	= "tRFC (0 = Auto)",
	.ui_helptext	= "Refresh Recovery Delay (100 - 1023, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 1023,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_trfcpb = SM_DECLARE_NUMBER({
	.opt_name	= "mem_trfcpb",
	.ui_name	= "tRFCpb (0 = Auto)",
	.ui_helptext	= "DDR5 Per-Bank Refresh Recovery Delay (60 - 65535, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 65535,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_trfc2 = SM_DECLARE_NUMBER({
	.opt_name	= "mem_trfc2",
	.ui_name	= "tRFC2 (0 = Auto)",
	.ui_helptext	= "DDR5 2x Fine-Granularity Refresh Recovery Delay (60 - 65535, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 65535,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_trfc4 = SM_DECLARE_NUMBER({
	.opt_name	= "mem_trfc4",
	.ui_name	= "tRFC4 (0 = Auto)",
	.ui_helptext	= "DDR5 4x Refresh Recovery Delay (60 - 65535, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 65535,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_trefi = SM_DECLARE_NUMBER({
	.opt_name	= "mem_trefi",
	.ui_name	= "tREFI (0 = Auto)",
	.ui_helptext	= "Refresh Interval (1000 - 65535, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 65535,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_tcwl = SM_DECLARE_NUMBER({
	.opt_name	= "mem_tcwl",
	.ui_name	= "tCWL (0 = Auto)",
	.ui_helptext	= "CAS Write Latency (20 - 64, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 64,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_tfaw = SM_DECLARE_NUMBER({
	.opt_name	= "mem_tfaw",
	.ui_name	= "tFAW (0 = Auto)",
	.ui_helptext	= "Four Activate Window Delay (16 - 63, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 63,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_trrd = SM_DECLARE_NUMBER({
	.opt_name	= "mem_trrd",
	.ui_name	= "tRRD (0 = Auto)",
	.ui_helptext	= "Row-to-Row Activate Delay (4 - 15, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 15,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_trrd_l = SM_DECLARE_NUMBER({
	.opt_name	= "mem_trrd_l",
	.ui_name	= "tRRD_L (0 = Auto)",
	.ui_helptext	= "Same-Bank-Group Activate-to-Activate Delay (4 - 80, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 80,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_trrd_s = SM_DECLARE_NUMBER({
	.opt_name	= "mem_trrd_s",
	.ui_name	= "tRRD_S (0 = Auto)",
	.ui_helptext	= "Different-Bank-Group Activate-to-Activate Delay (4 - 80, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 80,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_trtp = SM_DECLARE_NUMBER({
	.opt_name	= "mem_trtp",
	.ui_name	= "tRTP (0 = Auto)",
	.ui_helptext	= "Read-to-Precharge Delay (4 - 15, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 15,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_twtr = SM_DECLARE_NUMBER({
	.opt_name	= "mem_twtr",
	.ui_name	= "tWTR (0 = Auto)",
	.ui_helptext	= "Write-to-Read Delay (4 - 28, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 28,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_twtr_l = SM_DECLARE_NUMBER({
	.opt_name	= "mem_twtr_l",
	.ui_name	= "tWTR_L (0 = Auto)",
	.ui_helptext	= "Same-Bank-Group Write-to-Read Delay (4 - 127, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 127,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_twtr_s = SM_DECLARE_NUMBER({
	.opt_name	= "mem_twtr_s",
	.ui_name	= "tWTR_S (0 = Auto)",
	.ui_helptext	= "Different-Bank-Group Write-to-Read Delay (4 - 50, 0 = Auto).",
	.default_value	= 0,
	.min		= 0,
	.max		= 50,
	.step		= 1,
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_twr = SM_DECLARE_ENUM({
	.opt_name	= "mem_twr",
	.ui_name	= "tWR",
	.ui_helptext	= "Write Recovery Time. Used by Custom Timings.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Auto", 0 },
		{ "10", 10 },
		{ "12", 12 },
		{ "14", 14 },
		{ "16", 16 },
		{ "18", 18 },
		{ "20", 20 },
		{ "24", 24 },
		{ "30", 30 },
		{ "34", 34 },
		{ "40", 40 },
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mem_profile, 1));

static const struct sm_object mem_fast_boot = SM_DECLARE_BOOL({
	.opt_name	= "mem_fast_boot",
	.ui_name	= "Memory Fast Boot",
	.ui_helptext	= "Reuse saved training results. Disable to train memory on every boot.",
	.default_value	= true,
});

static const struct sm_object mem_recovery = SM_DECLARE_BOOL({
	.opt_name	= "mem_recovery",
	.ui_name	= "Memory & OC Failure Recovery Watchdog",
	.ui_helptext	= "Automatically revert to safe settings after two incomplete boots.",
	.default_value	= true,
});

static const struct sm_object mem_retry = SM_DECLARE_BOOL({
	.opt_name	= "mem_retry",
	.ui_name	= "Retry Settings After Recovery",
	.ui_helptext	= "Toggle in either direction to re-try custom Memory or CPU Lite Load settings.",
	.default_value	= false,
});

static const struct sm_object mem_rmt = SM_DECLARE_BOOL({
	.opt_name	= "mem_rmt",
	.ui_name	= "Rank Margin Tool (RMT)",
	.ui_helptext	= "Run Intel Rank Margin Tool during training and log margins to JCOM1/cbmem.",
	.default_value	= false,
});

static const struct sm_object mem_train_trace = SM_DECLARE_BOOL({
	.opt_name	= "mem_train_trace",
	.ui_name	= "MRC Training Trace (Serial)",
	.ui_helptext	= "Print step-by-step Intel MRC training states to the JCOM1 serial console.",
	.default_value	= false,
});

static struct sm_obj_form memory = {
	.ui_name = "Memory",
	.obj_list = (const struct sm_object *[]) {
		&mem_status,
		&mem_try_it,
		&mem_profile,
		&mem_max_freq,
		&mem_sagv,
		&mem_gear,
		&mem_nmode,
		&mem_safe_training,
		&mem_no_power_down,
		&mem_vdd_mv,
		&mem_vddq_mv,
		&mem_vpp_mv,
		&mem_tcl,
		&mem_trcd_trp,
		&mem_tras,
		&mem_trfc,
		&mem_trfcpb,
		&mem_trfc2,
		&mem_trfc4,
		&mem_trefi,
		&mem_tcwl,
		&mem_tfaw,
		&mem_trrd,
		&mem_trrd_l,
		&mem_trrd_s,
		&mem_trtp,
		&mem_twtr,
		&mem_twtr_l,
		&mem_twtr_s,
		&mem_twr,
		&mem_fast_boot,
		&mem_recovery,
		&mem_retry,
		&mem_rmt,
		&mem_train_trace,
		NULL
	},
};

/* =========================================================================
 * 5. Onboard Devices, Network Stack, Intel VMD RAID, & Board LEDs
 * ========================================================================= */
static const struct sm_object onboard_lan = SM_DECLARE_BOOL({
	.opt_name	= "onboard_lan",
	.ui_name	= "Onboard 2.5GbE LAN (RTL8125)",
	.ui_helptext	= "Enable the onboard Realtek RTL8125 2.5GbE controller (PCH RP1)."
			  " Disabling holds RTL8125 in hardware reset and turns off RJ45 LEDs.",
	.default_value	= true,
});

static const struct sm_object uefi_pxe_boot = SM_DECLARE_BOOL({
	.opt_name	= "uefi_pxe_boot",
	.ui_name	= "UEFI PXE & HTTP Network Boot (RTL8125 UNDI)",
	.ui_helptext	= "Load the Realtek RTL8125 UEFI UNDI driver for native UEFI PXE IPv4/IPv6"
			  " and UEFI HTTP Boot (off by default for fast 16s NVMe boot; iPXE Network"
			  " Boot is always available on-demand in the UEFI Boot Menu).",
	.default_value	= false,
}, WITH_DEP_VALUES(&onboard_lan, 1));

static const struct sm_object onboard_wifi = SM_DECLARE_ENUM({
	.opt_name	= "onboard_wifi",
	.ui_name	= "Onboard Wi-Fi 6E & Bluetooth",
	.ui_helptext	= "Controls M.2 E-Key Realtek RTL8852CE Wi-Fi 6E (PCH RP15) and USB"
			  " Bluetooth (USB2 Port 13) independently.",
	.default_value	= MS7D98_WIFI_BT_BOTH,
	.values		= (const struct sm_enum_value[]) {
		{ "Wi-Fi 6E + Bluetooth (Default)", MS7D98_WIFI_BT_BOTH },
		{ "Wi-Fi 6E Only", MS7D98_WIFI_ONLY },
		{ "Bluetooth Only", MS7D98_BT_ONLY },
		{ "Disabled", MS7D98_WIFI_BT_DISABLED },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object onboard_audio = SM_DECLARE_BOOL({
	.opt_name	= "onboard_audio",
	.ui_name	= "Onboard HD Audio (Realtek ALC897)",
	.ui_helptext	= "Enable the PCH High Definition Audio controller (00:1f.3).",
	.default_value	= true,
});

static const struct sm_object sata_controller = SM_DECLARE_BOOL({
	.opt_name	= "sata_controller",
	.ui_name	= "Onboard SATA AHCI Controller",
	.ui_helptext	= "Enable the PCH SATA 6Gb/s AHCI controller (00:17.0, SATA5..SATA8).",
	.default_value	= true,
});

static const struct sm_object sata_hotplug = SM_DECLARE_BOOL({
	.opt_name	= "sata_hotplug",
	.ui_name	= "SATA Hot Plug Support",
	.ui_helptext	= "Mark onboard SATA ports as hot-plug capable for eSATA or drive bays.",
	.default_value	= false,
}, WITH_DEP_VALUES(&sata_controller, 1));

static const struct sm_object sata_alpm = SM_DECLARE_BOOL({
	.opt_name	= "sata_alpm",
	.ui_name	= "SATA Aggressive Link Power Management (ALPM)",
	.ui_helptext	= "Allow AHCI SATA links to enter slumber/partial power states when idle."
			  " Disabled by default for maximum older SATA SSD/HDD compatibility.",
	.default_value	= false,
}, WITH_DEP_VALUES(&sata_controller, 1));

static const struct sm_object vmd_enable = SM_DECLARE_BOOL({
	.opt_name	= "vmd_enable",
	.ui_name	= "Intel VMD RAID Controller (00:0e.0)",
	.ui_helptext	= "Keep disabled (default) for native Linux/Windows NVMe & AHCI drivers."
			  " Enable to map NVMe & SATA storage under Intel VMD RAID (00:0e.0).",
	.default_value	= false,
});

static const struct sm_object parallel_port = SM_DECLARE_BOOL({
	.opt_name	= "parallel_port",
	.ui_name	= "Internal Parallel Port (JLPT1)",
	.ui_helptext	= "Enable the Nuvoton NCT6687D IEEE-1284 parallel port header (0x378, IRQ5).",
	.default_value	= true,
});

static const struct sm_object power_led_mode = SM_DECLARE_ENUM({
	.opt_name	= "power_led_mode",
	.ui_name	= "Front Panel Power LED (JFP1)",
	.ui_helptext	= "Controls the front-panel JFP1 Power LED via Nuvoton NCT6687D-W.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Solid / Dual Color (Default)", 0 },
		{ "Blinking (1 Hz)", 1 },
		{ "Off (Stealth)", 2 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object ez_debug_leds = SM_DECLARE_BOOL({
	.opt_name	= "ez_debug_leds",
	.ui_name	= "Onboard EZ Debug POST LEDs",
	.ui_helptext	= "Light the 4 onboard EZ Debug LEDs (CPU, DRAM, VGA, BOOT) during POST"
			  " milestones and turn all 4 off at OS handoff.",
	.default_value	= true,
});

static const struct sm_object post_beep = SM_DECLARE_BOOL({
	.opt_name	= "post_beep",
	.ui_name	= "POST Success Beep (JFP2 Speaker)",
	.ui_helptext	= "Emit a short 1 kHz confirmation beep on JFP2 when POST completes.",
	.default_value	= false,
});

static struct sm_obj_form devices_leds = {
	.ui_name = "Devices & LEDs",
	.obj_list = (const struct sm_object *[]) {
		&onboard_lan,
		&uefi_pxe_boot,
		&onboard_wifi,
		&onboard_audio,
		&sata_controller,
		&sata_hotplug,
		&sata_alpm,
		&vmd_enable,
		&parallel_port,
		&power_led_mode,
		&ez_debug_leds,
		&post_beep,
		NULL
	},
};

/* =========================================================================
 * 5b. Dedicated Mystic Light RGB Configuration Page (Live Hardware Preview)
 * ========================================================================= */
#define MYSTIC_COLOR_ENUM_LIST \
	{ "MSI Red (255, 0, 0)", MS7D98_RGB_COLOR_MSI_RED }, \
	{ "Pure White (255, 255, 255)", MS7D98_RGB_COLOR_PURE_WHITE }, \
	{ "Cyber Cyan (0, 255, 255)", MS7D98_RGB_COLOR_CYBER_CYAN }, \
	{ "Ocean Blue (0, 80, 255)", MS7D98_RGB_COLOR_OCEAN_BLUE }, \
	{ "Emerald Green (0, 255, 32)", MS7D98_RGB_COLOR_EMERALD_GREEN }, \
	{ "Royal Purple (160, 0, 255)", MS7D98_RGB_COLOR_ROYAL_PURPLE }, \
	{ "Amber Gold (255, 140, 0)", MS7D98_RGB_COLOR_AMBER_GOLD }, \
	{ "Sakura Pink (255, 32, 128)", MS7D98_RGB_COLOR_SAKURA_PINK }, \
	{ "Custom RGB (Manual 0-255 R/G/B)", MS7D98_RGB_COLOR_CUSTOM }

#define MYSTIC_SPEED_ENUM_LIST \
	{ "Slow / Smooth (MSI Default)", 0 }, \
	{ "Medium", 1 }, \
	{ "Fast", 2 }

#define MYSTIC_BRIGHTNESS_ENUM_LIST \
	{ "100% (Default)", 10 }, \
	{ "80%", 8 }, \
	{ "60%", 6 }, \
	{ "40%", 4 }, \
	{ "20%", 2 }, \
	{ "10%", 1 }

static const struct sm_object mystic_live_banner = SM_DECLARE_COMMENT({
	.ui_name	= "Live LED Preview Active: Changes preview immediately in RAM; press Save to store in flash",
	.ui_helptext	= "Preview updates use volatile MCU RAM (zero flash wear) and revert automatically"
			  " if you discard without saving. Saving commits permanently to Mystic Light flash.",
});

static const struct sm_object mystic_light_usb = SM_DECLARE_BOOL({
	.opt_name	= "mystic_light_usb",
	.ui_name	= "Onboard RGB LEDs (Mystic Light)",
	.ui_helptext	= "Master hardware on/off switch for onboard RGB & ARGB headers (JRGB1,"
			  " JARGB_V2_1, JARGB_V2_2) via the MSI Mystic Light MCU (1462:7d98).",
	.default_value	= true,
});

static const struct sm_object mystic_ctrl_mode = SM_DECLARE_ENUM({
	.opt_name	= "mystic_ctrl_mode",
	.ui_name	= "RGB Header Control Mode",
	.ui_helptext	= "Sync All Headers applies one unified effect across JRGB1, JARGB_V2_1, and"
			  " JARGB_V2_2. Independent Per-Header configures each header separately."
			  " Keep Current / OS Controlled leaves WebHID or OpenRGB lighting untouched.",
	.default_value	= MS7D98_RGB_CTRL_SYNC_ALL,
	.values		= (const struct sm_enum_value[]) {
		{ "Sync All Headers (Unified Effect & Color)", MS7D98_RGB_CTRL_SYNC_ALL },
		{ "Independent Per-Header (JRGB1 / JARGB_V2_1 / JARGB_V2_2)", MS7D98_RGB_CTRL_PER_HEADER },
		{ "Keep Current / OS Controlled (WebHID / OpenRGB)", MS7D98_RGB_CTRL_PASSTHROUGH },
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_light_usb, 1));

static const struct sm_object mystic_light_mode = SM_DECLARE_ENUM({
	.opt_name	= "mystic_light_mode",
	.ui_name	= "Mystic Light RGB Lighting Effect",
	.ui_helptext	= "Hardware lighting animation applied across all onboard RGB & ARGB headers.",
	.default_value	= MS7D98_RGB_RAINBOW_WAVE,
	.values		= (const struct sm_enum_value[]) {
		{ "Rainbow Wave (MSI Default)", MS7D98_RGB_RAINBOW_WAVE },
		{ "Static Color", MS7D98_RGB_STATIC },
		{ "Breathing", MS7D98_RGB_BREATHING },
		{ "Smooth Color Cycle", MS7D98_RGB_COLOR_CYCLE },
		{ "Flashing", MS7D98_RGB_FLASHING },
		{ "Double Flashing", MS7D98_RGB_DOUBLE_FLASHING },
		{ "Off (All Zones Dark)", MS7D98_RGB_OFF },
		{ "Keep Current / OS Controlled (OpenRGB)", MS7D98_RGB_KEEP_OS },
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_SYNC_ALL));

static const struct sm_object mystic_light_speed = SM_DECLARE_ENUM({
	.opt_name	= "mystic_light_speed",
	.ui_name	= "Mystic Light Animation Speed",
	.ui_helptext	= "Hardware animation speed for Rainbow Wave, Color Cycle, Breathing, and Flashing.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_SPEED_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_SYNC_ALL));

static const struct sm_object mystic_light_brightness = SM_DECLARE_ENUM({
	.opt_name	= "mystic_light_brightness",
	.ui_name	= "Mystic Light RGB Brightness",
	.ui_helptext	= "Hardware PWM brightness level across all JRGB and JARGB headers.",
	.default_value	= 10,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_BRIGHTNESS_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_SYNC_ALL));

static const struct sm_object mystic_light_color = SM_DECLARE_ENUM({
	.opt_name	= "mystic_light_color",
	.ui_name	= "Mystic Light RGB Color",
	.ui_helptext	= "Select a color preset or Custom RGB (0-255) for Static, Breathing, and Flashing modes.",
	.default_value	= MS7D98_RGB_COLOR_MSI_RED,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_COLOR_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_SYNC_ALL));

static const struct sm_object mystic_custom_r = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_custom_r",
	.ui_name	= "Custom Red Channel (0 - 255)",
	.ui_helptext	= "Manual 8-bit Red intensity (0 - 255).",
	.default_value	= 255,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&mystic_light_color, MS7D98_RGB_COLOR_CUSTOM));

static const struct sm_object mystic_custom_g = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_custom_g",
	.ui_name	= "Custom Green Channel (0 - 255)",
	.ui_helptext	= "Manual 8-bit Green intensity (0 - 255).",
	.default_value	= 0,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&mystic_light_color, MS7D98_RGB_COLOR_CUSTOM));

static const struct sm_object mystic_custom_b = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_custom_b",
	.ui_name	= "Custom Blue Channel (0 - 255)",
	.ui_helptext	= "Manual 8-bit Blue intensity (0 - 255).",
	.default_value	= 128,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&mystic_light_color, MS7D98_RGB_COLOR_CUSTOM));

/* --- Independent Header 1: JRGB1 (12V 4-Pin Analog RGB) --- */
static const struct sm_object mystic_jrgb1_mode = SM_DECLARE_ENUM({
	.opt_name	= "mystic_jrgb1_mode",
	.ui_name	= "JRGB1 (12V 4-Pin RGB) Effect",
	.ui_helptext	= "Independent lighting effect for the 12V 4-pin analog JRGB1 header.",
	.default_value	= MS7D98_RGB_STATIC,
	.values		= (const struct sm_enum_value[]) {
		{ "Static Color", MS7D98_RGB_STATIC },
		{ "Breathing", MS7D98_RGB_BREATHING },
		{ "Smooth Color Cycle", MS7D98_RGB_COLOR_CYCLE },
		{ "Flashing", MS7D98_RGB_FLASHING },
		{ "Double Flashing", MS7D98_RGB_DOUBLE_FLASHING },
		{ "Off", MS7D98_RGB_OFF },
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jrgb1_speed = SM_DECLARE_ENUM({
	.opt_name	= "mystic_jrgb1_speed",
	.ui_name	= "JRGB1 Animation Speed",
	.ui_helptext	= "Animation speed on JRGB1.",
	.default_value	= 1,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_SPEED_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jrgb1_brightness = SM_DECLARE_ENUM({
	.opt_name	= "mystic_jrgb1_brightness",
	.ui_name	= "JRGB1 Brightness",
	.ui_helptext	= "PWM brightness on JRGB1.",
	.default_value	= 10,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_BRIGHTNESS_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jrgb1_color = SM_DECLARE_ENUM({
	.opt_name	= "mystic_jrgb1_color",
	.ui_name	= "JRGB1 Color",
	.ui_helptext	= "Color preset or Custom RGB (0-255) on JRGB1.",
	.default_value	= MS7D98_RGB_COLOR_MSI_RED,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_COLOR_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jrgb1_r = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_jrgb1_r",
	.ui_name	= "JRGB1 Custom Red (0 - 255)",
	.ui_helptext	= "JRGB1 Red intensity (0 - 255).",
	.default_value	= 255,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&mystic_jrgb1_color, MS7D98_RGB_COLOR_CUSTOM));

static const struct sm_object mystic_jrgb1_g = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_jrgb1_g",
	.ui_name	= "JRGB1 Custom Green (0 - 255)",
	.ui_helptext	= "JRGB1 Green intensity (0 - 255).",
	.default_value	= 0,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&mystic_jrgb1_color, MS7D98_RGB_COLOR_CUSTOM));

static const struct sm_object mystic_jrgb1_b = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_jrgb1_b",
	.ui_name	= "JRGB1 Custom Blue (0 - 255)",
	.ui_helptext	= "JRGB1 Blue intensity (0 - 255).",
	.default_value	= 0,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&mystic_jrgb1_color, MS7D98_RGB_COLOR_CUSTOM));

/* --- Independent Header 2: JARGB_V2_1 (5V 3-Pin Addressable ARGB 1) --- */
static const struct sm_object mystic_jargb1_mode = SM_DECLARE_ENUM({
	.opt_name	= "mystic_jargb1_mode",
	.ui_name	= "JARGB_V2_1 (5V ARGB Header 1) Effect",
	.ui_helptext	= "Independent lighting effect for the 5V 3-pin addressable JARGB_V2_1 header.",
	.default_value	= MS7D98_RGB_RAINBOW_WAVE,
	.values		= (const struct sm_enum_value[]) {
		{ "Rainbow Wave", MS7D98_RGB_RAINBOW_WAVE },
		{ "Static Color", MS7D98_RGB_STATIC },
		{ "Breathing", MS7D98_RGB_BREATHING },
		{ "Smooth Color Cycle", MS7D98_RGB_COLOR_CYCLE },
		{ "Flashing", MS7D98_RGB_FLASHING },
		{ "Double Flashing", MS7D98_RGB_DOUBLE_FLASHING },
		{ "Off", MS7D98_RGB_OFF },
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jargb1_speed = SM_DECLARE_ENUM({
	.opt_name	= "mystic_jargb1_speed",
	.ui_name	= "JARGB_V2_1 Animation Speed",
	.ui_helptext	= "Animation speed on JARGB_V2_1.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_SPEED_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jargb1_brightness = SM_DECLARE_ENUM({
	.opt_name	= "mystic_jargb1_brightness",
	.ui_name	= "JARGB_V2_1 Brightness",
	.ui_helptext	= "PWM brightness on JARGB_V2_1.",
	.default_value	= 10,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_BRIGHTNESS_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jargb1_color = SM_DECLARE_ENUM({
	.opt_name	= "mystic_jargb1_color",
	.ui_name	= "JARGB_V2_1 Color",
	.ui_helptext	= "Color preset or Custom RGB (0-255) on JARGB_V2_1.",
	.default_value	= MS7D98_RGB_COLOR_CYBER_CYAN,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_COLOR_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jargb1_r = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_jargb1_r",
	.ui_name	= "JARGB_V2_1 Custom Red (0 - 255)",
	.ui_helptext	= "JARGB_V2_1 Red intensity (0 - 255).",
	.default_value	= 0,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&mystic_jargb1_color, MS7D98_RGB_COLOR_CUSTOM));

static const struct sm_object mystic_jargb1_g = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_jargb1_g",
	.ui_name	= "JARGB_V2_1 Custom Green (0 - 255)",
	.ui_helptext	= "JARGB_V2_1 Green intensity (0 - 255).",
	.default_value	= 255,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&mystic_jargb1_color, MS7D98_RGB_COLOR_CUSTOM));

static const struct sm_object mystic_jargb1_b = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_jargb1_b",
	.ui_name	= "JARGB_V2_1 Custom Blue (0 - 255)",
	.ui_helptext	= "JARGB_V2_1 Blue intensity (0 - 255).",
	.default_value	= 255,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&mystic_jargb1_color, MS7D98_RGB_COLOR_CUSTOM));

/* --- Independent Header 3: JARGB_V2_2 (5V 3-Pin Addressable ARGB 2) --- */
static const struct sm_object mystic_jargb2_mode = SM_DECLARE_ENUM({
	.opt_name	= "mystic_jargb2_mode",
	.ui_name	= "JARGB_V2_2 (5V ARGB Header 2) Effect",
	.ui_helptext	= "Independent lighting effect for the 5V 3-pin addressable JARGB_V2_2 header.",
	.default_value	= MS7D98_RGB_RAINBOW_WAVE,
	.values		= (const struct sm_enum_value[]) {
		{ "Rainbow Wave", MS7D98_RGB_RAINBOW_WAVE },
		{ "Static Color", MS7D98_RGB_STATIC },
		{ "Breathing", MS7D98_RGB_BREATHING },
		{ "Smooth Color Cycle", MS7D98_RGB_COLOR_CYCLE },
		{ "Flashing", MS7D98_RGB_FLASHING },
		{ "Double Flashing", MS7D98_RGB_DOUBLE_FLASHING },
		{ "Off", MS7D98_RGB_OFF },
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jargb2_speed = SM_DECLARE_ENUM({
	.opt_name	= "mystic_jargb2_speed",
	.ui_name	= "JARGB_V2_2 Animation Speed",
	.ui_helptext	= "Animation speed on JARGB_V2_2.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_SPEED_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jargb2_brightness = SM_DECLARE_ENUM({
	.opt_name	= "mystic_jargb2_brightness",
	.ui_name	= "JARGB_V2_2 Brightness",
	.ui_helptext	= "PWM brightness on JARGB_V2_2.",
	.default_value	= 10,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_BRIGHTNESS_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jargb2_color = SM_DECLARE_ENUM({
	.opt_name	= "mystic_jargb2_color",
	.ui_name	= "JARGB_V2_2 Color",
	.ui_helptext	= "Color preset or Custom RGB (0-255) on JARGB_V2_2.",
	.default_value	= MS7D98_RGB_COLOR_ROYAL_PURPLE,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_COLOR_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jargb2_r = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_jargb2_r",
	.ui_name	= "JARGB_V2_2 Custom Red (0 - 255)",
	.ui_helptext	= "JARGB_V2_2 Red intensity (0 - 255).",
	.default_value	= 160,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&mystic_jargb2_color, MS7D98_RGB_COLOR_CUSTOM));

static const struct sm_object mystic_jargb2_g = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_jargb2_g",
	.ui_name	= "JARGB_V2_2 Custom Green (0 - 255)",
	.ui_helptext	= "JARGB_V2_2 Green intensity (0 - 255).",
	.default_value	= 0,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&mystic_jargb2_color, MS7D98_RGB_COLOR_CUSTOM));

static const struct sm_object mystic_jargb2_b = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_jargb2_b",
	.ui_name	= "JARGB_V2_2 Custom Blue (0 - 255)",
	.ui_helptext	= "JARGB_V2_2 Blue intensity (0 - 255).",
	.default_value	= 255,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&mystic_jargb2_color, MS7D98_RGB_COLOR_CUSTOM));

/* --- Addressable ARGB Strip / Fan LED Pixel Counts (1 - 240) --- */
static const struct sm_object mystic_jargb1_leds = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_jargb1_leds",
	.ui_name	= "JARGB_V2_1 Addressable LED Count (1 - 240)",
	.ui_helptext	= "Number of addressable WS2812B/ARGB LEDs connected to JARGB_V2_1 (default 100).",
	.default_value	= 100,
	.min		= 1,
	.max		= 240,
	.step		= 1,
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_SYNC_ALL, MS7D98_RGB_CTRL_PER_HEADER));

static const struct sm_object mystic_jargb2_leds = SM_DECLARE_NUMBER({
	.opt_name	= "mystic_jargb2_leds",
	.ui_name	= "JARGB_V2_2 Addressable LED Count (1 - 240)",
	.ui_helptext	= "Number of addressable WS2812B/ARGB LEDs connected to JARGB_V2_2 (default 100).",
	.default_value	= 100,
	.min		= 1,
	.max		= 240,
	.step		= 1,
}, WITH_DEP_VALUES(&mystic_ctrl_mode, MS7D98_RGB_CTRL_SYNC_ALL, MS7D98_RGB_CTRL_PER_HEADER));

/* --- SMBus DDR5 DRAM RGB Lighting (G.Skill Trident Z / Trident Z5 / ENE 6K5830) --- */
static const struct sm_object mystic_dram_status = SM_DECLARE_COMMENT({
	.ui_name	= "DRAM RGB (SMBus)",
	.ui_helptext	= "Live PCH SMBus (00:1f.4) DRAM RGB controller detection status across"
			  " addresses 0x70..0x77 (G.Skill Trident Z / Trident Z5 / ENE 6K5830).",
}, WITH_CALLBACK(ms7d98_explorer_dram_rgb_cb));

static const struct sm_object dram_rgb_ctrl = SM_DECLARE_ENUM({
	.opt_name	= "dram_rgb_ctrl",
	.ui_name	= "DRAM RGB Lighting Control (SMBus)",
	.ui_helptext	= "Controls RGB DDR5 memory modules (such as G.Skill Trident Z5 RGB and"
			  " ENE 6K5830 / Aura DRAM) over PCH SMBus 0x70..0x77 with live BIOS"
			  " preview. Sync matches the Mystic Light theme above; Independent sets"
			  " a dedicated RAM effect & color; OS Controlled leaves OpenRGB / G.Skill"
			  " lighting untouched.",
	.default_value	= MS7D98_DRAM_RGB_SYNC_MYSTIC,
	.values		= (const struct sm_enum_value[]) {
		{ "Sync with Mystic Light Effect & Color (Default)", MS7D98_DRAM_RGB_SYNC_MYSTIC },
		{ "Independent DRAM RGB Effect & Color", MS7D98_DRAM_RGB_INDEPENDENT },
		{ "Keep Current / OS Controlled (G.Skill / OpenRGB)", MS7D98_DRAM_RGB_PASSTHROUGH },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object dram_rgb_mode = SM_DECLARE_ENUM({
	.opt_name	= "dram_rgb_mode",
	.ui_name	= "DRAM RGB Lighting Effect",
	.ui_helptext	= "Hardware autonomous lighting animation on installed SMBus RGB DIMMs.",
	.default_value	= MS7D98_RGB_RAINBOW_WAVE,
	.values		= (const struct sm_enum_value[]) {
		{ "Rainbow Flow (Default)", MS7D98_RGB_RAINBOW_WAVE },
		{ "Static Color", MS7D98_RGB_STATIC },
		{ "Breathing", MS7D98_RGB_BREATHING },
		{ "Smooth Color Cycle", MS7D98_RGB_COLOR_CYCLE },
		{ "Flashing", MS7D98_RGB_FLASHING },
		{ "Chase Fade (Single Color Comet)", MS7D98_DRAM_RGB_CHASE_FADE },
		{ "Rainbow Chase (Multi-Color Comet)", MS7D98_DRAM_RGB_RAINBOW_CHASE },
		{ "Off (DRAM LEDs Dark)", MS7D98_RGB_OFF },
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&dram_rgb_ctrl, MS7D98_DRAM_RGB_INDEPENDENT));

static const struct sm_object dram_rgb_speed = SM_DECLARE_ENUM({
	.opt_name	= "dram_rgb_speed",
	.ui_name	= "DRAM RGB Animation Speed",
	.ui_helptext	= "Hardware animation speed on installed SMBus RGB DIMMs.",
	.default_value	= 2,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_SPEED_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&dram_rgb_ctrl, MS7D98_DRAM_RGB_INDEPENDENT));

static const struct sm_object dram_rgb_brightness = SM_DECLARE_ENUM({
	.opt_name	= "dram_rgb_brightness",
	.ui_name	= "DRAM RGB Brightness",
	.ui_helptext	= "Color intensity scaling for Static, Breathing, Flashing, and Chase Fade modes.",
	.default_value	= 10,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_BRIGHTNESS_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&dram_rgb_ctrl, MS7D98_DRAM_RGB_INDEPENDENT));

static const struct sm_object dram_rgb_color = SM_DECLARE_ENUM({
	.opt_name	= "dram_rgb_color",
	.ui_name	= "DRAM RGB Color",
	.ui_helptext	= "Color preset or Custom RGB (0-255) for Static, Breathing, Flashing, and Chase Fade.",
	.default_value	= MS7D98_RGB_COLOR_CYBER_CYAN,
	.values		= (const struct sm_enum_value[]) {
		MYSTIC_COLOR_ENUM_LIST,
		SM_ENUM_VALUE_END
	},
}, WITH_DEP_VALUES(&dram_rgb_ctrl, MS7D98_DRAM_RGB_INDEPENDENT));

static const struct sm_object dram_rgb_r = SM_DECLARE_NUMBER({
	.opt_name	= "dram_rgb_r",
	.ui_name	= "DRAM RGB Custom Red (0 - 255)",
	.ui_helptext	= "DRAM RGB Red intensity (0 - 255).",
	.default_value	= 0,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&dram_rgb_color, MS7D98_RGB_COLOR_CUSTOM));

static const struct sm_object dram_rgb_g = SM_DECLARE_NUMBER({
	.opt_name	= "dram_rgb_g",
	.ui_name	= "DRAM RGB Custom Green (0 - 255)",
	.ui_helptext	= "DRAM RGB Green intensity (0 - 255).",
	.default_value	= 255,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&dram_rgb_color, MS7D98_RGB_COLOR_CUSTOM));

static const struct sm_object dram_rgb_b = SM_DECLARE_NUMBER({
	.opt_name	= "dram_rgb_b",
	.ui_name	= "DRAM RGB Custom Blue (0 - 255)",
	.ui_helptext	= "DRAM RGB Blue intensity (0 - 255).",
	.default_value	= 255,
	.min		= 0,
	.max		= 255,
	.step		= 5,
}, WITH_DEP_VALUES(&dram_rgb_color, MS7D98_RGB_COLOR_CUSTOM));

static const struct sm_object mystic_light_usb_port = SM_DECLARE_BOOL({
	.opt_name	= "mystic_light_usb_port",
	.ui_name	= "Mystic Light USB Port (1462:7d98)",
	.ui_helptext	= "Keep enabled (default) so BIOS, WebHID, and OpenRGB can control the"
			  " Mystic Light MCU on USB2 Port 10. Disable only to hide USB2 Port 10.",
	.default_value	= true,
});

static struct sm_obj_form mystic_light_rgb = {
	.ui_name = "Mystic Light RGB",
	.obj_list = (const struct sm_object *[]) {
		&mystic_live_banner,
		&mystic_light_usb,
		&mystic_ctrl_mode,
		&mystic_light_mode,
		&mystic_light_speed,
		&mystic_light_brightness,
		&mystic_light_color,
		&mystic_custom_r,
		&mystic_custom_g,
		&mystic_custom_b,
		&mystic_jrgb1_mode,
		&mystic_jrgb1_speed,
		&mystic_jrgb1_brightness,
		&mystic_jrgb1_color,
		&mystic_jrgb1_r,
		&mystic_jrgb1_g,
		&mystic_jrgb1_b,
		&mystic_jargb1_mode,
		&mystic_jargb1_speed,
		&mystic_jargb1_brightness,
		&mystic_jargb1_color,
		&mystic_jargb1_r,
		&mystic_jargb1_g,
		&mystic_jargb1_b,
		&mystic_jargb2_mode,
		&mystic_jargb2_speed,
		&mystic_jargb2_brightness,
		&mystic_jargb2_color,
		&mystic_jargb2_r,
		&mystic_jargb2_g,
		&mystic_jargb2_b,
		&mystic_jargb1_leds,
		&mystic_jargb2_leds,
		&mystic_dram_status,
		&dram_rgb_ctrl,
		&dram_rgb_mode,
		&dram_rgb_speed,
		&dram_rgb_brightness,
		&dram_rgb_color,
		&dram_rgb_r,
		&dram_rgb_g,
		&dram_rgb_b,
		&mystic_light_usb_port,
		NULL
	},
};

/* =========================================================================
 * 6. Power, Standby Rails, & Wake Events
 * ========================================================================= */
static const struct sm_object erp_ready = SM_DECLARE_BOOL({
	.opt_name	= "erp_ready",
	.ui_name	= "ErP Ready (EuP 2013 Deep S4/S5)",
	.ui_helptext	= "Reduce S4/S5 shutdown standby power below 0.5 W by shutting off the"
			  " 5V_DUAL USB/LAN standby rails and disabling S4/S5 wake-up events.",
	.default_value	= false,
});

static const struct sm_object usb_standby_power = SM_DECLARE_BOOL({
	.opt_name	= "usb_standby_power",
	.ui_name	= "USB Standby Power at S4/S5",
	.ui_helptext	= "Keep +5V USB VBUS power active while shut down for charging/peripherals.",
	.default_value	= true,
}, WITH_DEP_VALUES(&erp_ready, 0));

static const struct sm_object wake_on_lan = SM_DECLARE_BOOL({
	.opt_name	= "wake_on_lan",
	.ui_name	= "Resume By Onboard LAN / PCI-E",
	.ui_helptext	= "Allow onboard Realtek RTL8125 2.5GbE LAN and PCIe devices to wake from S3/S4/S5.",
	.default_value	= false,
}, WITH_DEP_VALUES(&erp_ready, 0));

static const struct sm_object wake_on_usb = SM_DECLARE_BOOL({
	.opt_name	= "wake_on_usb",
	.ui_name	= "Resume By USB Device",
	.ui_helptext	= "Allow USB keyboards, mice, or receivers to wake from sleep or soft-off.",
	.default_value	= false,
}, WITH_DEP_VALUES(&erp_ready, 0));

static const struct sm_object wake_on_rtc = SM_DECLARE_BOOL({
	.opt_name	= "wake_on_rtc",
	.ui_name	= "Resume By RTC Alarm (Fixed Schedule)",
	.ui_helptext	= "Automatically wake or power on from S3/S4/S5 at the scheduled RTC time.",
	.default_value	= false,
}, WITH_DEP_VALUES(&erp_ready, 0));

static const struct sm_object rtc_wake_day = SM_DECLARE_NUMBER({
	.opt_name	= "rtc_wake_day",
	.ui_name	= "RTC Alarm Day of Month (0 = Every Day)",
	.ui_helptext	= "Day of month (1 - 31) or 0 to wake every day.",
	.default_value	= 0,
	.min		= 0,
	.max		= 31,
	.step		= 1,
}, WITH_DEP_VALUES(&wake_on_rtc, 1));

static const struct sm_object rtc_wake_hour = SM_DECLARE_NUMBER({
	.opt_name	= "rtc_wake_hour",
	.ui_name	= "RTC Alarm Hour (0 - 23)",
	.ui_helptext	= "24-hour hardware RTC wake hour (0 - 23, normally UTC in Linux).",
	.default_value	= 0,
	.min		= 0,
	.max		= 23,
	.step		= 1,
}, WITH_DEP_VALUES(&wake_on_rtc, 1));

static const struct sm_object rtc_wake_min = SM_DECLARE_NUMBER({
	.opt_name	= "rtc_wake_min",
	.ui_name	= "RTC Alarm Minute (0 - 59)",
	.ui_helptext	= "Hardware RTC wake minute (0 - 59).",
	.default_value	= 0,
	.min		= 0,
	.max		= 59,
	.step		= 1,
}, WITH_DEP_VALUES(&wake_on_rtc, 1));

static const struct sm_object rtc_wake_sec = SM_DECLARE_NUMBER({
	.opt_name	= "rtc_wake_sec",
	.ui_name	= "RTC Alarm Second (0 - 59)",
	.ui_helptext	= "Hardware RTC wake second (0 - 59).",
	.default_value	= 0,
	.min		= 0,
	.max		= 59,
	.step		= 1,
}, WITH_DEP_VALUES(&wake_on_rtc, 1));

static struct sm_obj_form power = {
	.ui_name = "Power",
	.obj_list = (const struct sm_object *[]) {
		&power_on_after_fail,
		&erp_ready,
		&usb_standby_power,
		&wake_on_lan,
		&wake_on_usb,
		&wake_on_rtc,
		&rtc_wake_day,
		&rtc_wake_hour,
		&rtc_wake_min,
		&rtc_wake_sec,
		NULL
	},
};

/* =========================================================================
 * 7. Platform, BIOS UI Style, Integrated Graphics, & Security
 * ========================================================================= */
static const struct sm_object bios_ui_mode = SM_DECLARE_ENUM({
	.opt_name	= "bios_ui_mode",
	.ui_name	= "BIOS Setup Interface Style",
	.ui_helptext	= "Selects the mouse-driven LVGL Graphical BIOS Setup UI (with automatic"
			  " text fallback when a JCOM1 serial console is active) or the classic"
			  " keyboard-driven UEFI text UI. Press F9 anytime to reset defaults.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Graphical Mouse UI (Auto Text on JCOM1 Serial)", 0 },
		{ "Graphical Mouse UI (Always)", 1 },
		{ "Classic Fast Text & Serial UI", 2 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object edk2_serial_console = SM_DECLARE_ENUM({
	.opt_name	= "edk2_serial_console",
	.ui_name	= "Serial Console (JCOM1) Mode",
	.ui_helptext	= "Auto enables the RS-232 serial console in coreboot and UEFI only"
			  " when an active cable or terminal is detected on JCOM1, saving ~10s"
			  " of POST time and keeping the graphical UI fast during desktop use.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Auto (When JCOM1 Active)", 0 },
		{ "Always Enabled", 1 },
		{ "Disabled", 2 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object boot_timeout_sec = SM_DECLARE_ENUM({
	.opt_name	= "boot_timeout_sec",
	.ui_name	= "Boot Menu Prompt Timeout",
	.ui_helptext	= "Seconds to wait at the UEFI boot splash for ESC / F2 / Down before"
			  " launching the OS. 1 second (default) saves 2s per boot while keeping"
			  " hotkey entry easy; 0 seconds boots immediately.",
	.default_value	= 1,
	.values		= (const struct sm_enum_value[]) {
		{ "0 Seconds (Instant Boot)", 0 },
		{ "1 Second (Fast Default)", 1 },
		{ "2 Seconds", 2 },
		{ "3 Seconds", 3 },
		{ "5 Seconds", 5 },
		{ "10 Seconds", 10 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object bootup_numlock = SM_DECLARE_BOOL({
	.opt_name	= "bootup_numlock",
	.ui_name	= "Bootup NumLock State",
	.ui_helptext	= "Turn keyboard NumLock LED and numeric keypad mode ON automatically at POST.",
	.default_value	= true,
});

static const struct sm_object tco_watchdog = SM_DECLARE_BOOL({
	.opt_name	= "tco_watchdog",
	.ui_name	= "PCH TCO Hardware Watchdog (iTCO_wdt)",
	.ui_helptext	= "Enable the Intel PCH TCO hardware watchdog timer for OS supervision.",
	.default_value	= true,
});

static struct sm_obj_form platform = {
	.ui_name = "Platform",
	.obj_list = (const struct sm_object *[]) {
		&bios_ui_mode,
		&edk2_serial_console,
		&boot_timeout_sec,
		&bootup_numlock,
		&tco_watchdog,
		&me_state,
		&me_state_counter,
		&legacy_8254_timer,
		&vtd,
		NULL
	},
};

static void chassis_status_update(struct sm_object *new)
{
	const struct chipset_power_state *ps = pmc_get_power_state();
	const bool open = (ps && (ps->tco2_sts & TCO2_INTRD_DET)) ||
			  (tco_read_reg(TCO2_STS) & TCO2_INTRD_DET);

	new->sm_comment.ui_name = open ?
		"JCI1 Sensor State: OPEN / LATCHED (Normal if JCI1 header is unpopulated)" :
		"JCI1 Sensor State: Closed / Clear";
}

static const struct sm_object chassis_status = SM_DECLARE_COMMENT({
	.ui_name	= "JCI1 Sensor State",
	.ui_helptext	= "Live PCH TCO2_STS INTRD_DET latch status on the 2-pin JCI1 header.",
}, WITH_CALLBACK(chassis_status_update));

static const struct sm_object chassis_intrusion = SM_DECLARE_ENUM({
	.opt_name	= "chassis_intrusion",
	.ui_name	= "Chassis Intrusion Detection (JCI1)",
	.ui_helptext	= "Enable only when a normally-closed chassis switch is connected to"
			  " JCI1. Logs an alert and sounds 3 warning beeps if opened.",
	.default_value	= 0,
	.values		= (const struct sm_enum_value[]) {
		{ "Disabled (Default)", 0 },
		{ "Enabled (Log & Warning Beep)", 1 },
		{ "Reset Intrusion Latch", 2 },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object spi_bios_lock = SM_DECLARE_BOOL({
	.opt_name	= "spi_bios_lock",
	.ui_name	= "SPI BIOS Write Lock",
	.ui_helptext	= "Keep disabled (default) to allow in-OS BIOS updates via flashrom -p internal."
			  " Enable to write-protect the SPI BIOS region from the OS.",
	.default_value	= false,
});

static const struct sm_object tpm_mode = SM_DECLARE_ENUM({
	.opt_name	= "tpm_mode",
	.ui_name	= "Trusted Computing (TPM 2.0 Device)",
	.ui_helptext	= "Selects Intel PTT (integrated CSME fTPM 2.0 at 0xfed40000 for Windows 11,"
			  " systemd-cryptenroll, and Measured Boot), a discrete TPM 2.0 module on"
			  " JTPM1, or disables TPM 2.0.",
	.default_value	= MS7D98_TPM_INTEL_PTT,
	.values		= (const struct sm_enum_value[]) {
		{ "Intel PTT (Integrated fTPM 2.0, Default)", MS7D98_TPM_INTEL_PTT },
		{ "Discrete TPM 2.0 Module (JTPM1 Header)", MS7D98_TPM_DTPM_JTPM1 },
		{ "Disabled", MS7D98_TPM_DISABLED },
		SM_ENUM_VALUE_END
	},
});

static const struct sm_object cpu_vmx = SM_DECLARE_BOOL({
	.opt_name	= "cpu_vmx",
	.ui_name	= "Intel Virtualization Technology (VMX / VT-x)",
	.ui_helptext	= "Enable hardware CPU virtualization extensions for KVM, QEMU, Hyper-V, and Docker.",
	.default_value	= true,
});

static const struct sm_object cpu_aes = SM_DECLARE_BOOL({
	.opt_name	= "cpu_aes",
	.ui_name	= "CPU AES-NI Hardware Encryption",
	.ui_helptext	= "Enable Intel AES-NI hardware cryptographic acceleration instructions.",
	.default_value	= true,
});

static const struct sm_object cfg_lock = SM_DECLARE_BOOL({
	.opt_name	= "cfg_lock",
	.ui_name	= "CFG Lock (MSR 0xE2 Package C-State Lock)",
	.ui_helptext	= "Lock MSR_PKG_CST_CONFIG_CONTROL (0xE2 bit 15) before OS handoff (Intel/MSI"
			  " Default: Enabled). Disable to leave MSR 0xE2 unlocked for OS power"
			  " management, VFIO, or OpenCore/macOS kernels.",
	.default_value	= true,
});

static const struct sm_object spd_write_disable = SM_DECLARE_BOOL({
	.opt_name	= "spd_write_disable",
	.ui_name	= "SMBus DDR5 SPD Write Lockdown",
	.ui_helptext	= "Keep disabled (MSI DDR5 default) so Linux spd5118 can select SPD5118"
			  " register pages for live DDR5 DIMM temperatures and OS lighting tools"
			  " (OpenRGB / G.Skill Trident Z Lighting Control) can access SMBus cleanly"
			  " (SPD EEPROM blocks remain write-protected in the DIMM hub). Enable to"
			  " block all SMBus 0x50-0x57 writes in PCH hardware.",
	.default_value	= false,
});

static struct sm_obj_form security = {
	.ui_name = "Security",
	.obj_list = (const struct sm_object *[]) {
		&tpm_mode,
		&cpu_vmx,
		&cpu_aes,
		&intel_tme,
		&cfg_lock,
		&spi_bios_lock,
		&spd_write_disable,
		&chassis_status,
		&chassis_intrusion,
		NULL
	},
};

static struct sm_obj_form igpu = {
	.ui_name = "Integrated Graphics",
	.obj_list = (const struct sm_object *[]) {
		&igd_enabled,
		&igd_dvmt,
		&igd_aperture,
		NULL
	},
};

static struct sm_obj_form *sm_root[] = {
	&board_explorer,
	&hardware_monitor,
	&performance,
	&memory,
	&devices_leds,
	&mystic_light_rgb,
	&power,
	&platform,
	&igpu,
	&security,
	NULL
};

/* Keep the setup default in sync with Kconfig (8254 is wanted for S3 on this board) */
static const struct cfr_default_override mb_cfr_overrides[] = {
	CFR_OVERRIDE_BOOL("legacy_8254_timer", CONFIG(USE_LEGACY_8254_TIMER)),
	CFR_OVERRIDE_END
};

void mb_cfr_setup_menu(struct lb_cfr *cfr_root)
{
	cfr_register_overrides(mb_cfr_overrides);
	cfr_write_setup_menu(cfr_root, sm_root);
}
