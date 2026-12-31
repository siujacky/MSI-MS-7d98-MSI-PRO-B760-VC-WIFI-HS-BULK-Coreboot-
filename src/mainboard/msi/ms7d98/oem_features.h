/* SPDX-License-Identifier: GPL-2.0-only */

#ifndef MSI_MS7D98_OEM_FEATURES_H
#define MSI_MS7D98_OEM_FEATURES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Clean-room hardware register & policy helpers for MSI PRO B760-VC WIFI HS BULK
 * (MS-7D98 Rev 2.0, DDR5), matching OEM E7D98IMS.C70 PEI/DXE/SMM behavior:
 *   - 35_PowerLossPei / 39_ProjectConfig_PEI / 291_PowerLossSmi (AC Power Loss)
 *   - 31_NuvEUPPei / 281_NuvEUPSmi (ErP Ready & 5V_DUAL USB/LAN Standby Rails)
 *   - 49_NCT6687DPeiInit / 290_PowerLed (JFP1 Front-Panel Power LED S0 & S3)
 *   - 40_ProjectConfig_PEIEarly (4-mode Onboard Wi-Fi 6E & Bluetooth control)
 *   - 57_MsiOcPei / 133_CoolerSelector (MSI CPU Cooler Tuning & CPU Lite Load)
 *   - 148_MsiOcMemSPDDxe / 59_MsiOcMemSPDPei (Memory Try It! DDR5 presets)
 *   - 139_HardwareMonitorDxeTenFan / 166_RHProtocol / 231_FanData (HWM & Fan IV)
 *   - 292_WakEvn / 276_UsbS5Wakeup (LAN/PCIe, USB, and RTC Alarm wake masks)
 *   - 152_SioProtocol / 375_AMITSE / 129_Setup (Mystic Light 1462:7d98 RGB LEDs)
 */

enum ms7d98_ac_loss_mode {
	MS7D98_AC_LOSS_OFF = 0,
	MS7D98_AC_LOSS_ON = 1,
	MS7D98_AC_LOSS_LAST_STATE = 2,
};

enum ms7d98_wifi_bt_mode {
	MS7D98_WIFI_BT_DISABLED = 0,
	MS7D98_WIFI_BT_BOTH = 1,
	MS7D98_WIFI_ONLY = 2,
	MS7D98_BT_ONLY = 3,
};

enum ms7d98_cooler_profile {
	MS7D98_COOLER_INTEL_DEFAULT = 0, /* Boxed Cooler: SKU baseline PL1/PL2/IccMax */
	MS7D98_COOLER_TOWER_AIR = 1,     /* MSI Performance: 253W PL1 / 253W PL2 / 307A */
	MS7D98_COOLER_WATER = 2,         /* MSI Unlimited: 4095W PL1 / 4095W PL2 / 307A */
	MS7D98_COOLER_CUSTOM = 3,        /* Custom manual PL1 / PL2 Watts */
};

enum ms7d98_fan_profile {
	MS7D98_FAN_DEFAULT = 0,
	MS7D98_FAN_SILENT = 1,
	MS7D98_FAN_PERFORMANCE = 2,
	MS7D98_FAN_FULL_SPEED = 3,
	MS7D98_FAN_CUSTOM = 4,
};

/* Board voltage sensor indices calibrated on live MS-7D98 NCT6687D-W silicon */
enum ms7d98_voltage_rail {
	MS7D98_RAIL_12V = 0,   /* VIN0 (EC P1 0x20/0x21): 12x resistor divider */
	MS7D98_RAIL_5V = 1,    /* VIN1 (EC P1 0x22/0x23):  5x resistor divider */
	MS7D98_RAIL_VCORE = 2, /* VIN2 (EC P1 0x24/0x25):  1x direct sense */
	MS7D98_RAIL_DRAM = 4,  /* VIN4 (EC P1 0x28/0x29):  2x resistor divider */
	MS7D98_RAIL_CPUSA = 6, /* VIN6 (EC P1 0x2c/0x2d):  1x direct sense */
	MS7D98_RAIL_3V3 = 8,   /* VCC  (EC P1 0x30/0x31):  1x internal sense */
};

/* MSI CPU Lite Load modes (AcLoadline / DcLoadline in 1/100 mOhm) */
enum ms7d98_lite_load_mode {
	MS7D98_LITE_LOAD_AUTO = 0,
	MS7D98_LITE_LOAD_MODE_1 = 1,
	MS7D98_LITE_LOAD_MODE_12 = 12,
	MS7D98_LITE_LOAD_MODE_18 = 18,
	MS7D98_LITE_LOAD_CUSTOM = 19,
};

/* MSI "Memory Try It!" one-click DDR5 frequency/timing/voltage presets */
enum ms7d98_mem_try_it {
	MS7D98_TRY_IT_DISABLED = 0,
	MS7D98_TRY_IT_4800_CL36 = 1,
	MS7D98_TRY_IT_4800_CL40 = 2,
	MS7D98_TRY_IT_5200_CL36 = 3,
	MS7D98_TRY_IT_5200_CL40 = 4,
	MS7D98_TRY_IT_5600_CL36 = 5,
	MS7D98_TRY_IT_5600_CL40 = 6,
	MS7D98_TRY_IT_6000_CL36 = 7,
	MS7D98_TRY_IT_6000_CL40 = 8,
	MS7D98_TRY_IT_6400_CL38 = 9,
	MS7D98_TRY_IT_MAX = 9,
};

/*
 * Onboard MSI Mystic Light USB HID RGB Controller (1462:7d98 on USB2 Port 10):
 *   - 64-byte Interrupt OUT/IN Report 0x01 controls the persistent MCU master
 *     RGB output switch (0xB0 handshake, 0xBA query, 0xBB set byte[6] = 0/1;
 *     OEM 129_Setup VarOffset 0x13bf defaults to 0 on HS BULK, blanking LEDs).
 *   - 185-byte HID Feature Report 0x52 configures per-zone effects, RGB colors,
 *     and brightness across JRGB1, JARGB_V2_1, JARGB_V2_2, and sync zones.
 */
#define MS7D98_MYSTIC_VID		0x1462U
#define MS7D98_MYSTIC_PID		0x7d98U
#define MS7D98_MYSTIC_CMD_LEN		64U
#define MS7D98_MYSTIC_REPORT52_LEN	185U
#define MS7D98_MYSTIC_CMD_HANDSHAKE	0xb0U
#define MS7D98_MYSTIC_CMD_QUERY_ENABLE	0xbaU
#define MS7D98_MYSTIC_CMD_SET_ENABLE	0xbbU
#define MS7D98_MYSTIC_ACK_MAGIC		0x5aU

enum ms7d98_mystic_ctrl_mode {
	MS7D98_RGB_CTRL_SYNC_ALL = 0,
	MS7D98_RGB_CTRL_PER_HEADER = 1,
	MS7D98_RGB_CTRL_PASSTHROUGH = 2,
	MS7D98_RGB_CTRL_MAX = 2,
};

enum ms7d98_mystic_light_mode {
	MS7D98_RGB_KEEP_OS = 0,
	MS7D98_RGB_RAINBOW_WAVE = 1,
	MS7D98_RGB_STATIC = 2,
	MS7D98_RGB_BREATHING = 3,
	MS7D98_RGB_COLOR_CYCLE = 4,
	MS7D98_RGB_FLASHING = 5,
	MS7D98_RGB_DOUBLE_FLASHING = 6,
	MS7D98_RGB_OFF = 7,
	MS7D98_RGB_MODE_MAX = 7,
};

enum ms7d98_mystic_light_color {
	MS7D98_RGB_COLOR_MSI_RED = 0,
	MS7D98_RGB_COLOR_PURE_WHITE = 1,
	MS7D98_RGB_COLOR_CYBER_CYAN = 2,
	MS7D98_RGB_COLOR_OCEAN_BLUE = 3,
	MS7D98_RGB_COLOR_EMERALD_GREEN = 4,
	MS7D98_RGB_COLOR_ROYAL_PURPLE = 5,
	MS7D98_RGB_COLOR_AMBER_GOLD = 6,
	MS7D98_RGB_COLOR_SAKURA_PINK = 7,
	MS7D98_RGB_COLOR_CUSTOM = 8,
	MS7D98_RGB_COLOR_MAX = 8,
};

struct ms7d98_mystic_zone_cfg {
	uint8_t mode;
	uint8_t color_preset;
	uint8_t r;
	uint8_t g;
	uint8_t b;
	uint8_t speed;
	uint8_t brightness;
};

struct ms7d98_mystic_cfg {
	bool enable;
	uint8_t ctrl_mode;
	struct ms7d98_mystic_zone_cfg sync;
	struct ms7d98_mystic_zone_cfg jrgb1;
	struct ms7d98_mystic_zone_cfg jargb1;
	struct ms7d98_mystic_zone_cfg jargb2;
	uint8_t jargb1_leds;
	uint8_t jargb2_leds;
};

struct ms7d98_ac_loss_regs {
	uint8_t ldn_a_eb;
	uint8_t ldn_a_e7;
	uint8_t ldn_a_ec;
	uint8_t ldn_d_f0;
};

struct ms7d98_standby_regs {
	uint8_t ldn_d_30;
	uint8_t ec_p0_3d;
};

struct ms7d98_power_led_regs {
	uint8_t ldn_d_e7;
	uint8_t ldn_d_e8;
};

struct ms7d98_wake_masks {
	bool enable_pcie_wake;
	bool enable_pme_b0;
	bool program_rtc_alarm;
	bool disable_rtc_wake;
};

struct ms7d98_custom_fan_points {
	unsigned int temp_c[4];
	unsigned int pwm_pct[4];
	unsigned int pump_pwm_pct;
};

struct ms7d98_ddr5_preset {
	uint16_t freq_mts;
	uint16_t vdd_mv;
	uint8_t tcl;
	uint8_t trcd_trp;
	uint8_t tras;
	uint8_t tcwl;
	uint8_t nmode;
};

static inline struct ms7d98_ac_loss_regs ms7d98_calc_ac_loss_regs(
	unsigned int mode, bool entering_s4_s5,
	uint8_t ldn_a_eb, uint8_t ldn_a_e7, uint8_t ldn_a_ec, uint8_t ldn_d_f0)
{
	struct ms7d98_ac_loss_regs r;
	const uint8_t f0_base = (uint8_t)((ldn_d_f0 & 0x0cU) | 0x30U);

	switch (mode) {
	case MS7D98_AC_LOSS_ON:
		r.ldn_a_eb = (uint8_t)((ldn_a_eb & ~0x60U) | 0x20U);
		r.ldn_a_e7 = (uint8_t)(ldn_a_e7 | 0x10U);
		r.ldn_a_ec = ldn_a_ec;
		r.ldn_d_f0 = (uint8_t)(f0_base | 0x01U);
		break;
	case MS7D98_AC_LOSS_LAST_STATE:
		r.ldn_a_eb = (uint8_t)((ldn_a_eb & ~0x60U) | 0x60U);
		if (entering_s4_s5) {
			/* Clean OS shutdown/hibernate to S4/S5: stay OFF after AC loss */
			r.ldn_a_e7 = (uint8_t)(ldn_a_e7 & ~0x10U);
			r.ldn_a_ec = (uint8_t)(ldn_a_ec | 0x01U);
		} else {
			/* Running in S0: power back ON if AC power drops unexpectedly */
			r.ldn_a_e7 = (uint8_t)(ldn_a_e7 | 0x10U);
			r.ldn_a_ec = (uint8_t)(ldn_a_ec & ~0x01U);
		}
		r.ldn_d_f0 = f0_base;
		break;
	case MS7D98_AC_LOSS_OFF:
	default:
		r.ldn_a_eb = (uint8_t)(ldn_a_eb & ~0x60U);
		r.ldn_a_e7 = (uint8_t)(ldn_a_e7 & ~0x10U);
		r.ldn_a_ec = (uint8_t)(ldn_a_ec | 0x01U);
		r.ldn_d_f0 = f0_base;
		break;
	}

	return r;
}

static inline struct ms7d98_standby_regs ms7d98_calc_standby_regs(
	bool erp_ready, bool usb_standby_power, bool wake_on_usb, bool wake_on_lan,
	bool entering_s4_s5, uint8_t ldn_d_30, uint8_t ec_p0_3d)
{
	struct ms7d98_standby_regs r;
	uint8_t d30 = (uint8_t)((ldn_d_30 & 0x7eU) | 0x20U);
	uint8_t ec3d = (uint8_t)(ec_p0_3d & ~0xc0U);

	if (erp_ready)
		d30 |= 0x81U;

	if (!entering_s4_s5) {
		/* Keep 5V_DUAL USB rail active throughout S0 and S3 suspend-to-RAM */
		ec3d |= 0x40U;
		if (wake_on_lan && !erp_ready)
			ec3d |= 0x80U;
	} else if (!erp_ready) {
		if (usb_standby_power || wake_on_usb)
			ec3d |= 0x40U;
		if (wake_on_lan)
			ec3d |= 0x80U;
	}

	r.ldn_d_30 = d30;
	r.ec_p0_3d = ec3d;
	return r;
}

static inline struct ms7d98_power_led_regs ms7d98_calc_power_led_regs(
	unsigned int power_led_mode, bool entering_s3)
{
	struct ms7d98_power_led_regs r;

	switch (power_led_mode) {
	case 1:
		/* ~1 Hz Blinking in S0 and S3 (OEM 290_PowerLed mode 1) */
		r.ldn_d_e7 = 0x20U;
		r.ldn_d_e8 = 0x05U;
		break;
	case 2:
		/* Off (stealth front-panel mode) */
		r.ldn_d_e7 = 0x88U;
		r.ldn_d_e8 = 0x00U;
		break;
	default:
		/* Solid in S0 (0x07), Dual-Color Standby in S3 (0x70) */
		r.ldn_d_e7 = 0x88U;
		r.ldn_d_e8 = entering_s3 ? 0x70U : 0x07U;
		break;
	}

	return r;
}

static inline bool ms7d98_wifi_pcie_enabled(unsigned int wifi_mode)
{
	return wifi_mode != MS7D98_WIFI_BT_DISABLED && wifi_mode != MS7D98_BT_ONLY;
}

static inline bool ms7d98_bt_usb_enabled(unsigned int wifi_mode)
{
	return wifi_mode != MS7D98_WIFI_BT_DISABLED && wifi_mode != MS7D98_WIFI_ONLY;
}

/*
 * Resolve CPU PL1/PL2 package power limits in Watts without ever clobbering
 * Intel's SKU-specific PL2 (e.g. 219 W on i7-14700F) when at defaults, and
 * capping at 4095 W so (watts * 8) <= 0x7ff8 fits in 15-bit PKG_POWER_LIMIT_MASK.
 */
static inline void ms7d98_resolve_cooler_pl(
	unsigned int cooler_profile, unsigned int custom_pl1_w, unsigned int custom_pl2_w,
	uint16_t sku_pl1_w, uint16_t sku_pl2_w, uint16_t *out_pl1_w, uint16_t *out_pl2_w)
{
	uint16_t pl1 = sku_pl1_w;
	uint16_t pl2 = sku_pl2_w;

	switch (cooler_profile) {
	case MS7D98_COOLER_TOWER_AIR:
		pl1 = 253;
		pl2 = (sku_pl2_w > 253) ? sku_pl2_w : 253;
		break;
	case MS7D98_COOLER_WATER:
		pl1 = 4095;
		pl2 = 4095;
		break;
	case MS7D98_COOLER_CUSTOM:
		if (custom_pl1_w > 0) {
			if (custom_pl1_w < 35)
				custom_pl1_w = 35;
			else if (custom_pl1_w > 4095)
				custom_pl1_w = 4095;
			pl1 = (uint16_t)custom_pl1_w;
		}
		if (custom_pl2_w > 0) {
			if (custom_pl2_w < 35)
				custom_pl2_w = 35;
			else if (custom_pl2_w > 4095)
				custom_pl2_w = 4095;
			pl2 = (uint16_t)custom_pl2_w;
		}
		if (pl2 > 0 && pl2 < pl1)
			pl2 = pl1;
		break;
	case MS7D98_COOLER_INTEL_DEFAULT:
	default:
		break;
	}

	*out_pl1_w = pl1;
	*out_pl2_w = pl2;
}

/*
 * OEM 57_MsiOcPei raises IA VR IccMax from 279A (65W 8P RPL-S baseline) to 307A
 * (1228 in 1/4A units) when Tower Air or Water Cooler tuning is selected on 8P
 * desktop CPUs (baseline >= 220A), leaving lower-TDP i3/35W SKUs at Intel spec.
 */
static inline uint16_t ms7d98_resolve_cooler_icc_max_quarter_amp(
	unsigned int cooler_profile, uint16_t current_icc_max_qa)
{
	const uint16_t min_8p_qa = 220 * 4;
	const uint16_t msi_oc_qa = 307 * 4;

	if ((cooler_profile == MS7D98_COOLER_TOWER_AIR ||
	     cooler_profile == MS7D98_COOLER_WATER) &&
	    current_icc_max_qa >= min_8p_qa &&
	    current_icc_max_qa < msi_oc_qa)
		return msi_oc_qa;

	return current_icc_max_qa;
}

static inline bool ms7d98_get_fan_curve(
	unsigned int fan_profile, bool is_pump, uint8_t temps[7], uint16_t speeds[7])
{
	static const uint8_t silent_t[7] = { 45, 60, 72, 82, 90, 95, 100 };
	static const uint16_t silent_s[7] = { 15, 25, 42, 62, 80, 92, 100 };
	static const uint16_t silent_pump_s[7] = { 70, 75, 80, 85, 90, 95, 100 };

	static const uint8_t perf_t[7] = { 35, 48, 60, 72, 80, 85, 90 };
	static const uint16_t perf_s[7] = { 35, 50, 68, 82, 90, 95, 100 };

	static const uint8_t full_t[7] = { 32, 32, 32, 32, 32, 32, 32 };
	static const uint16_t full_s[7] = { 100, 100, 100, 100, 100, 100, 100 };

	const uint8_t *src_t = NULL;
	const uint16_t *src_s = NULL;

	switch (fan_profile) {
	case MS7D98_FAN_SILENT:
		src_t = silent_t;
		src_s = is_pump ? silent_pump_s : silent_s;
		break;
	case MS7D98_FAN_PERFORMANCE:
		src_t = is_pump ? full_t : perf_t;
		src_s = is_pump ? full_s : perf_s;
		break;
	case MS7D98_FAN_FULL_SPEED:
		src_t = full_t;
		src_s = full_s;
		break;
	case MS7D98_FAN_DEFAULT:
	default:
		return false;
	}

	for (size_t i = 0; i < 7; i++) {
		temps[i] = src_t[i];
		speeds[i] = src_s[i];
	}
	return true;
}

/*
 * Build a monotonically non-decreasing 7-point NCT6687D Smart Fan IV curve
 * from 4 user-editable BIOS Setup control points + thermal safety ceiling
 * (>= 90% at 95 C, 100% at 100 C) so nct6687d_hwm.c's hardware validator
 * always accepts the curve cleanly.
 */
static inline void ms7d98_build_custom_fan_curve(
	const struct ms7d98_custom_fan_points *pts, bool is_pump,
	uint8_t temps[7], uint16_t speeds[7])
{
	if (is_pump) {
		unsigned int duty = pts->pump_pwm_pct;
		if (duty < 40)
			duty = 40;
		else if (duty > 100)
			duty = 100;
		static const uint8_t pump_t[7] = { 40, 55, 70, 80, 90, 95, 100 };
		for (size_t i = 0; i < 7; i++) {
			temps[i] = pump_t[i];
			if (i < 5)
				speeds[i] = (uint16_t)duty;
			else if (i == 5)
				speeds[i] = (duty > 95) ? (uint16_t)duty : 95;
			else
				speeds[i] = 100;
		}
		return;
	}

	uint8_t pt[4];
	uint16_t ps[4];

	for (size_t i = 0; i < 4; i++) {
		unsigned int t = pts->temp_c[i];
		unsigned int s = pts->pwm_pct[i];
		if (t < 20)
			t = 20;
		else if (t > 100)
			t = 100;
		if (s > 100)
			s = 100;
		if (i > 0) {
			if (t < pt[i - 1])
				t = pt[i - 1];
			if (s < ps[i - 1])
				s = ps[i - 1];
		}
		pt[i] = (uint8_t)t;
		ps[i] = (uint16_t)s;
	}

	/* Expand 4 user points into 7 NCT6687D points with midpoints & safety tail */
	temps[0] = pt[0];
	speeds[0] = ps[0];

	temps[1] = (uint8_t)((pt[0] + pt[1]) / 2U);
	speeds[1] = (uint16_t)((ps[0] + ps[1]) / 2U);

	temps[2] = pt[1];
	speeds[2] = ps[1];

	temps[3] = pt[2];
	speeds[3] = ps[2];

	temps[4] = pt[3];
	speeds[4] = ps[3];

	temps[5] = (pt[3] > 95) ? pt[3] : 95;
	speeds[5] = (ps[3] > 90) ? ps[3] : 90;

	temps[6] = 100;
	speeds[6] = 100;
}

/* NCT6687D EC Page 1 raw 12-bit voltage sensor -> millivolts (1 mV / LSB) */
static inline uint32_t ms7d98_ec_raw_to_millivolts(uint8_t hi, uint8_t lo)
{
	return ((uint32_t)hi * 16U) + (((uint32_t)lo >> 4) & 0x0fU);
}

static inline uint32_t ms7d98_scale_board_rail_mv(
	enum ms7d98_voltage_rail rail, uint8_t hi, uint8_t lo)
{
	const uint32_t raw_mv = ms7d98_ec_raw_to_millivolts(hi, lo);

	switch (rail) {
	case MS7D98_RAIL_12V:
		return raw_mv * 12U;
	case MS7D98_RAIL_5V:
		return raw_mv * 5U;
	case MS7D98_RAIL_DRAM:
		return raw_mv * 2U;
	case MS7D98_RAIL_VCORE:
	case MS7D98_RAIL_CPUSA:
	case MS7D98_RAIL_3V3:
	default:
		return raw_mv;
	}
}

static inline unsigned int ms7d98_ec_duty_to_pct(uint8_t duty_raw)
{
	return ((unsigned int)duty_raw * 100U + 127U) / 255U;
}

/*
 * Resolve MSI CPU Lite Load AC/DC loadlines (in 1/100 mOhm units).
 * Modes 1..12 lower AC loadline from 0.10..1.10 mOhm while keeping DC loadline
 * matched to the Richtek RT3628AE physical VRM droop impedance (1.10 mOhm on
 * 65W-150W desktop SKUs) so RAPL package power telemetry remains accurate.
 * Modes 13..18 raise AC/DC from 1.20..1.70 mOhm; Mode 19 applies custom AC/DC.
 * When in CMOS watchdog recovery, all custom undervolts are bypassed safely.
 */
static inline bool ms7d98_resolve_cpu_lite_load(
	unsigned int mode, unsigned int custom_ac, unsigned int custom_dc,
	bool in_recovery, uint16_t sku_ac, uint16_t sku_dc,
	uint16_t *out_ac, uint16_t *out_dc)
{
	static const uint16_t mode_ac[19] = {
		0,   /* 0: Auto */
		10,  /* Mode 1:  0.10 mOhm */
		20,  /* Mode 2:  0.20 mOhm */
		30,  /* Mode 3:  0.30 mOhm */
		40,  /* Mode 4:  0.40 mOhm */
		50,  /* Mode 5:  0.50 mOhm */
		60,  /* Mode 6:  0.60 mOhm */
		70,  /* Mode 7:  0.70 mOhm */
		80,  /* Mode 8:  0.80 mOhm */
		85,  /* Mode 9:  0.85 mOhm (MSI Typical Undervolt Sweet Spot) */
		90,  /* Mode 10: 0.90 mOhm */
		100, /* Mode 11: 1.00 mOhm */
		110, /* Mode 12: 1.10 mOhm (Intel 65W/125W/150W Baseline) */
		120, /* Mode 13: 1.20 mOhm */
		130, /* Mode 14: 1.30 mOhm */
		140, /* Mode 15: 1.40 mOhm */
		150, /* Mode 16: 1.50 mOhm */
		160, /* Mode 17: 1.60 mOhm */
		170, /* Mode 18: 1.70 mOhm (Intel 35W Baseline) */
	};

	*out_ac = sku_ac;
	*out_dc = sku_dc;

	if (in_recovery || mode == MS7D98_LITE_LOAD_AUTO)
		return false;

	if (mode >= 1 && mode <= 18) {
		const uint16_t ac = mode_ac[mode];
		const uint16_t base_dc = sku_dc ? sku_dc : 110;
		*out_ac = ac;
		*out_dc = (ac > base_dc) ? ac : base_dc;
		return true;
	}

	if (mode == MS7D98_LITE_LOAD_CUSTOM) {
		bool changed = false;
		if (custom_ac > 0) {
			if (custom_ac < 10)
				custom_ac = 10;
			else if (custom_ac > 250)
				custom_ac = 250;
			*out_ac = (uint16_t)custom_ac;
			changed = true;
		}
		if (custom_dc > 0) {
			if (custom_dc < 10)
				custom_dc = 10;
			else if (custom_dc > 250)
				custom_dc = 250;
			*out_dc = (uint16_t)custom_dc;
			changed = true;
		}
		return changed;
	}

	return false;
}

static inline bool ms7d98_get_mem_try_it_preset(
	unsigned int preset_id, struct ms7d98_ddr5_preset *out)
{
	static const struct ms7d98_ddr5_preset tbl[MS7D98_TRY_IT_MAX + 1] = {
		[MS7D98_TRY_IT_4800_CL36] = { 4800, 1150, 36, 38, 76, 34, 2 },
		[MS7D98_TRY_IT_4800_CL40] = { 4800, 1100, 40, 40, 77, 38, 2 },
		[MS7D98_TRY_IT_5200_CL36] = { 5200, 1250, 36, 38, 76, 34, 2 },
		[MS7D98_TRY_IT_5200_CL40] = { 5200, 1200, 40, 40, 80, 38, 2 },
		[MS7D98_TRY_IT_5600_CL36] = { 5600, 1250, 36, 38, 76, 34, 2 },
		[MS7D98_TRY_IT_5600_CL40] = { 5600, 1250, 40, 40, 84, 38, 2 },
		[MS7D98_TRY_IT_6000_CL36] = { 6000, 1350, 36, 38, 76, 34, 2 },
		[MS7D98_TRY_IT_6000_CL40] = { 6000, 1350, 40, 40, 84, 38, 2 },
		[MS7D98_TRY_IT_6400_CL38] = { 6400, 1400, 38, 40, 84, 36, 2 },
	};

	if (preset_id == 0 || preset_id > MS7D98_TRY_IT_MAX || !out)
		return false;

	*out = tbl[preset_id];
	return true;
}

/* Guarantee >= 1 active P-core at all times; 0xff means all P-cores active */
static inline uint8_t ms7d98_clamp_active_p_cores(unsigned int opt_val, bool in_recovery)
{
	if (in_recovery || opt_val == 0 || opt_val >= 8)
		return 0xffU;
	return (uint8_t)opt_val;
}

/* 0 disables all E-cores (pure P-core mode); 0xff means all E-cores active */
static inline uint8_t ms7d98_clamp_active_e_cores(unsigned int opt_val, bool in_recovery)
{
	if (in_recovery || opt_val > 16)
		return 0xffU;
	return (uint8_t)opt_val;
}

static inline uint8_t ms7d98_calc_tcc_offset(unsigned int max_temp_c, uint8_t tj_max_c)
{
	if (!tj_max_c)
		tj_max_c = 100;
	if (max_temp_c == 0 || max_temp_c >= tj_max_c)
		return 0;
	if (max_temp_c < 65)
		max_temp_c = 65;
	const unsigned int off = tj_max_c - max_temp_c;
	return (off > 0x3fU) ? 0x3fU : (uint8_t)off;
}

static inline uint8_t ms7d98_encode_rtc_field(
	unsigned int val, unsigned int max_val, bool dm_binary)
{
	if (val > max_val)
		val = 0;
	if (dm_binary)
		return (uint8_t)val;
	return (uint8_t)(((val / 10U) << 4) | (val % 10U));
}

static inline struct ms7d98_wake_masks ms7d98_calc_wake_masks(
	bool erp_ready, bool wake_on_lan, bool wake_on_usb, bool wake_on_rtc,
	bool entering_s4_s5)
{
	struct ms7d98_wake_masks m = { 0 };

	if (erp_ready && entering_s4_s5) {
		m.disable_rtc_wake = true;
		return m;
	}

	m.enable_pcie_wake = wake_on_lan;
	m.enable_pme_b0 = wake_on_lan || wake_on_usb;
	m.program_rtc_alarm = wake_on_rtc;
	return m;
}

static inline void ms7d98_build_mystic_cmd(
	uint8_t cmd, bool enable, uint8_t out_pkt[MS7D98_MYSTIC_CMD_LEN])
{
	for (size_t i = 0; i < MS7D98_MYSTIC_CMD_LEN; i++)
		out_pkt[i] = 0;
	out_pkt[0] = 0x01U;
	out_pkt[1] = cmd;
	if (cmd == MS7D98_MYSTIC_CMD_SET_ENABLE)
		out_pkt[6] = enable ? 0x01U : 0x00U;
}

static inline void ms7d98_get_mystic_rgb(
	unsigned int color_preset, uint8_t *r, uint8_t *g, uint8_t *b)
{
	static const uint8_t palette[8][3] = {
		[MS7D98_RGB_COLOR_MSI_RED]       = { 0xff, 0x00, 0x00 },
		[MS7D98_RGB_COLOR_PURE_WHITE]    = { 0xff, 0xff, 0xff },
		[MS7D98_RGB_COLOR_CYBER_CYAN]    = { 0x00, 0xff, 0xff },
		[MS7D98_RGB_COLOR_OCEAN_BLUE]    = { 0x00, 0x50, 0xff },
		[MS7D98_RGB_COLOR_EMERALD_GREEN] = { 0x00, 0xff, 0x20 },
		[MS7D98_RGB_COLOR_ROYAL_PURPLE]  = { 0xa0, 0x00, 0xff },
		[MS7D98_RGB_COLOR_AMBER_GOLD]    = { 0xff, 0x8c, 0x00 },
		[MS7D98_RGB_COLOR_SAKURA_PINK]   = { 0xff, 0x20, 0x80 },
	};

	if (color_preset >= 8)
		color_preset = MS7D98_RGB_COLOR_MSI_RED;

	*r = palette[color_preset][0];
	*g = palette[color_preset][1];
	*b = palette[color_preset][2];
}

static inline void ms7d98_resolve_mystic_zone_rgb(
	const struct ms7d98_mystic_zone_cfg *zcfg, uint8_t *r, uint8_t *g, uint8_t *b)
{
	if (zcfg->color_preset == MS7D98_RGB_COLOR_CUSTOM) {
		*r = zcfg->r;
		*g = zcfg->g;
		*b = zcfg->b;
		return;
	}
	ms7d98_get_mystic_rgb(zcfg->color_preset, r, g, b);
}

static inline void ms7d98_apply_mystic_zone(
	uint8_t *out_report, uint8_t z, const struct ms7d98_mystic_zone_cfg *zcfg,
	bool is_analog_12v)
{
	unsigned int bright = zcfg->brightness;
	if (bright == 0 || bright > 10)
		bright = 10;
	const uint8_t bright_bits = (uint8_t)((bright & 0x0fU) << 2);
	const uint8_t speed_bits = (uint8_t)((zcfg->speed <= 2 ? zcfg->speed : 0U) & 0x03U);

	if (zcfg->mode == MS7D98_RGB_OFF || zcfg->mode == MS7D98_RGB_KEEP_OS) {
		out_report[z + 0] = 0x00U;
		out_report[z + 1] = 0x00U;
		out_report[z + 2] = 0x00U;
		out_report[z + 3] = 0x00U;
		out_report[z + 4] = (uint8_t)((out_report[z + 4] & 0x80U) | bright_bits);
		out_report[z + 8] = 0x80U;
		return;
	}

	if (zcfg->mode == MS7D98_RGB_RAINBOW_WAVE || zcfg->mode == MS7D98_RGB_COLOR_CYCLE) {
		const bool use_wave = (zcfg->mode == MS7D98_RGB_RAINBOW_WAVE) && !is_analog_12v;
		out_report[z + 0] = use_wave ? 0x1aU : 0x19U;
		out_report[z + 4] = (uint8_t)((out_report[z + 4] & 0x80U) | bright_bits | speed_bits);
		out_report[z + 8] = is_analog_12v ? 0x80U : 0x00U;
		return;
	}

	uint8_t effect = 0x01U;
	switch (zcfg->mode) {
	case MS7D98_RGB_BREATHING:
		effect = 0x02U;
		break;
	case MS7D98_RGB_FLASHING:
		effect = 0x03U;
		break;
	case MS7D98_RGB_DOUBLE_FLASHING:
		effect = 0x04U;
		break;
	case MS7D98_RGB_STATIC:
	default:
		effect = 0x01U;
		break;
	}

	uint8_t r = 0xffU, g = 0x00U, b = 0x00U;
	ms7d98_resolve_mystic_zone_rgb(zcfg, &r, &g, &b);
	out_report[z + 0] = effect;
	out_report[z + 1] = r;
	out_report[z + 2] = g;
	out_report[z + 3] = b;
	out_report[z + 4] = (uint8_t)((out_report[z + 4] & 0x80U) | bright_bits | speed_bits);
	out_report[z + 8] = (uint8_t)((out_report[z + 8] & 0x01U) | 0x80U);
}

static inline bool ms7d98_build_mystic_report52_ex(
	const struct ms7d98_mystic_cfg *cfg, const uint8_t *cur_report, bool persist,
	uint8_t out_report[MS7D98_MYSTIC_REPORT52_LEN])
{
	/* Verified 185-byte MS-7D98 1462:7d98 factory Rainbow Wave Feature Report 0x52 */
	static const uint8_t factory_52[MS7D98_MYSTIC_REPORT52_LEN] = {
		0x52,
		/* z=1   JRGB1 (10B) */
		0x19, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		/* z=11  JPIPE1 (10B) */
		0x1a, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		/* z=21  JPIPE2 (10B) */
		0x1a, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		/* z=31  JARGB_V2_1 (11B, byte[41]=100 LEDs) */
		0x1a, 0xff, 0x00, 0x00, 0x28, 0xff, 0x00, 0x00, 0x00, 0x00, 0x64,
		/* z=42  JARGB_V2_2 (11B, byte[52]=100 LEDs) */
		0x1a, 0xff, 0x00, 0x00, 0x28, 0xff, 0x00, 0x00, 0x00, 0x00, 0x64,
		/* z=53  JCORSAIR (11B, byte[63]=12 LEDs) */
		0x00, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x80, 0x00, 0x0c,
		/* z=64  CORSAIR_OUTER (10B) */
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		/* z=74  ONBOARD_LED_0 Master Sync (10B) */
		0x1a, 0xff, 0x00, 0x00, 0xa8, 0xff, 0x00, 0x00, 0x01, 0x04,
		/* z=84..124 ONBOARD_LED_1..5 (5 x 10B) */
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		0x00, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x00,
		/* z=134 JRGB2 (10B) */
		0x19, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x00, 0x00,
		/* z=144..174 ONBOARD_LED_6..9 (4 x 10B) */
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x05,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x05,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x05,
		0x01, 0xff, 0x00, 0x00, 0x28, 0x00, 0xff, 0x00, 0x80, 0x05,
		/* byte[184] save_data */
		0x00,
	};
	static const uint8_t zones[18] = {
		1, 11, 21, 31, 42, 53, 64, 74, 84, 94, 104, 114, 124, 134, 144, 154, 164, 174
	};

	if (!cfg || !out_report || cfg->ctrl_mode > MS7D98_RGB_CTRL_MAX ||
	    cfg->ctrl_mode == MS7D98_RGB_CTRL_PASSTHROUGH)
		return false;

	if (cfg->ctrl_mode == MS7D98_RGB_CTRL_SYNC_ALL &&
	    (cfg->sync.mode == MS7D98_RGB_KEEP_OS || cfg->sync.mode > MS7D98_RGB_MODE_MAX))
		return false;

	for (size_t i = 0; i < MS7D98_MYSTIC_REPORT52_LEN; i++)
		out_report[i] = factory_52[i];

	if (cur_report && cur_report[0] == 0x52U) {
		if (cur_report[41] != 0)
			out_report[41] = cur_report[41];
		if (cur_report[52] != 0)
			out_report[52] = cur_report[52];
		if (cur_report[63] != 0)
			out_report[63] = cur_report[63];
	}
	if (cfg->jargb1_leds >= 1 && cfg->jargb1_leds <= 240)
		out_report[41] = cfg->jargb1_leds;
	if (cfg->jargb2_leds >= 1 && cfg->jargb2_leds <= 240)
		out_report[52] = cfg->jargb2_leds;

	if (cfg->ctrl_mode == MS7D98_RGB_CTRL_PER_HEADER) {
		/* Disable ONBOARD_LED_0 sync-all override so headers run independently */
		out_report[74 + 0] = 0x00U;
		out_report[74 + 8] = 0x00U;
		ms7d98_apply_mystic_zone(out_report, 1, &cfg->jrgb1, true);
		ms7d98_apply_mystic_zone(out_report, 134, &cfg->jrgb1, true);
		out_report[134 + 8] = (cfg->jrgb1.mode == MS7D98_RGB_RAINBOW_WAVE ||
				       cfg->jrgb1.mode == MS7D98_RGB_COLOR_CYCLE) ? 0x00U : 0x80U;
		ms7d98_apply_mystic_zone(out_report, 31, &cfg->jargb1, false);
		ms7d98_apply_mystic_zone(out_report, 42, &cfg->jargb2, false);
		out_report[184] = persist ? 0x01U : 0x00U;
		return true;
	}

	/* Sync-All mode across all 18 zones */
	unsigned int bright = cfg->sync.brightness;
	if (bright == 0 || bright > 10)
		bright = 10;
	const uint8_t bright_bits = (uint8_t)((bright & 0x0fU) << 2);
	const uint8_t speed_bits = (uint8_t)((cfg->sync.speed <= 2 ? cfg->sync.speed : 0U) & 0x03U);

	if (cfg->sync.mode == MS7D98_RGB_RAINBOW_WAVE) {
		for (size_t i = 0; i < 18; i++) {
			const uint8_t z = zones[i];
			out_report[z + 4] = (uint8_t)((out_report[z + 4] & 0x80U) | bright_bits | speed_bits);
		}
		out_report[184] = persist ? 0x01U : 0x00U;
		return true;
	}

	if (cfg->sync.mode == MS7D98_RGB_COLOR_CYCLE) {
		for (size_t i = 0; i < 18; i++) {
			const uint8_t z = zones[i];
			if (z == 53 || z == 124) {
				out_report[z + 4] = (uint8_t)((out_report[z + 4] & 0x80U) | bright_bits);
				continue;
			}
			out_report[z + 0] = 0x19U;
			out_report[z + 4] = (uint8_t)((out_report[z + 4] & 0x80U) | bright_bits | speed_bits);
		}
		out_report[74 + 8] = 0x01U;
		out_report[184] = persist ? 0x01U : 0x00U;
		return true;
	}

	for (size_t i = 0; i < 18; i++)
		ms7d98_apply_mystic_zone(out_report, zones[i], &cfg->sync, false);

	out_report[74 + 8] = 0x81U;
	out_report[184] = persist ? 0x01U : 0x00U;
	return true;
}

static inline bool ms7d98_build_mystic_report52(
	unsigned int mode, unsigned int color_preset, unsigned int brightness_level,
	const uint8_t *cur_report, bool persist,
	uint8_t out_report[MS7D98_MYSTIC_REPORT52_LEN])
{
	struct ms7d98_mystic_cfg cfg = {
		.enable = true,
		.ctrl_mode = MS7D98_RGB_CTRL_SYNC_ALL,
		.sync = {
			.mode = (uint8_t)mode,
			.color_preset = (uint8_t)color_preset,
			.speed = (mode == MS7D98_RGB_RAINBOW_WAVE) ? 0U : 1U,
			.brightness = (uint8_t)brightness_level,
		},
	};
	return ms7d98_build_mystic_report52_ex(&cfg, cur_report, persist, out_report);
}

#endif /* MSI_MS7D98_OEM_FEATURES_H */
