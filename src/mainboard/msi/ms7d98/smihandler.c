/* SPDX-License-Identifier: GPL-2.0-only */

#include <acpi/acpi.h>
#include <arch/io.h>
#include <cpu/x86/smm.h>
#include <device/pnp.h>
#include <intelblocks/pmclib.h>
#include <option.h>
#include <pc80/mc146818rtc.h>
#include <soc/pm.h>
#include <superio/nuvoton/nct6687d/nct6687d.h>
#include <superio/nuvoton/nct6687d/nct6687d_ec.h>
#include "oem_features.h"

#define SIO_PORT 0x4e
#define EC_IO_BASE 0xa20

static uint8_t smm_ec_read_page(uint8_t page, uint8_t index)
{
	uint8_t val;

	outb(0xff, EC_IO_BASE + EC_PORT0_PAGE);
	outb(page, EC_IO_BASE + EC_PORT0_PAGE);
	outb(index, EC_IO_BASE + EC_PORT0_INDEX);
	val = inb(EC_IO_BASE + EC_PORT0_DATA);
	outb(0xff, EC_IO_BASE + EC_PORT0_PAGE);
	return val;
}

static void smm_ec_write_page(uint8_t page, uint8_t index, uint8_t val)
{
	outb(0xff, EC_IO_BASE + EC_PORT0_PAGE);
	outb(page, EC_IO_BASE + EC_PORT0_PAGE);
	outb(index, EC_IO_BASE + EC_PORT0_INDEX);
	outb(val, EC_IO_BASE + EC_PORT0_DATA);
	outb(0xff, EC_IO_BASE + EC_PORT0_PAGE);
}

static void program_sio_sleep_state(u8 slp_typ, bool erp_ready, bool usb_stby,
				    bool wake_usb, bool wake_lan)
{
	const bool entering_s4_s5 = (slp_typ == ACPI_S4 || slp_typ == ACPI_S5);
	const unsigned int ac_mode = get_uint_option("power_on_after_fail",
						     CONFIG_MAINBOARD_POWER_FAILURE_STATE);

	outb(0x87, SIO_PORT);
	outb(0x87, SIO_PORT);

	/* 1. Front-panel JFP1 Power LED S3 standby behavior (OEM 290_PowerLed) */
	if (slp_typ == ACPI_S3) {
		const struct ms7d98_power_led_regs led =
			ms7d98_calc_power_led_regs(get_uint_option("power_led_mode", 0), true);
		pnp_write_index(SIO_PORT, 0x07, NCT6687D_SLEEP_PWR);
		pnp_write_index(SIO_PORT, 0xe7, led.ldn_d_e7);
		pnp_write_index(SIO_PORT, 0xe8, led.ldn_d_e8);
	}

	/* 2. AC Power Loss "Last State" S4/S5 off-latch (OEM 291_PowerLossSmi) */
	if (entering_s4_s5) {
		pnp_write_index(SIO_PORT, 0x07, NCT6687D_ACPI);
		const uint8_t eb = pnp_read_index(SIO_PORT, 0xeb);
		const uint8_t e7 = pnp_read_index(SIO_PORT, 0xe7);
		const uint8_t ec = pnp_read_index(SIO_PORT, 0xec);

		pnp_write_index(SIO_PORT, 0x07, NCT6687D_SLEEP_PWR);
		const uint8_t f0 = pnp_read_index(SIO_PORT, 0xf0);

		const struct ms7d98_ac_loss_regs ac =
			ms7d98_calc_ac_loss_regs(ac_mode, true, eb, e7, ec, f0);

		pnp_write_index(SIO_PORT, 0x07, NCT6687D_ACPI);
		pnp_write_index(SIO_PORT, 0xeb, ac.ldn_a_eb);
		pnp_write_index(SIO_PORT, 0xe7, ac.ldn_a_e7);
		pnp_write_index(SIO_PORT, 0xec, ac.ldn_a_ec);

		pnp_write_index(SIO_PORT, 0x07, NCT6687D_SLEEP_PWR);
		pnp_write_index(SIO_PORT, 0xf0, ac.ldn_d_f0);
	}

	/* 3. ErP Ready deep-sleep & 5V_DUAL USB / LAN standby rails (OEM 281_NuvEUPSmi) */
	pnp_write_index(SIO_PORT, 0x07, NCT6687D_SLEEP_PWR);
	const uint8_t d30 = pnp_read_index(SIO_PORT, 0x30);
	const uint8_t ec3d = smm_ec_read_page(0, 0x3d);
	const struct ms7d98_standby_regs stby =
		ms7d98_calc_standby_regs(erp_ready, usb_stby, wake_usb, wake_lan,
					 entering_s4_s5, d30, ec3d);
	pnp_write_index(SIO_PORT, 0x30, stby.ldn_d_30);

	outb(0xaa, SIO_PORT);

	smm_ec_write_page(0, 0x3d, stby.ec_p0_3d);
}

static void program_rtc_wake_alarm(void)
{
	const uint8_t ctrl = cmos_read(RTC_CONTROL);
	const bool dm_bin = (ctrl & RTC_DM_BINARY) != 0;

	const uint8_t day = ms7d98_encode_rtc_field(get_uint_option("rtc_wake_day", 0), 31, dm_bin);
	const uint8_t hr  = ms7d98_encode_rtc_field(get_uint_option("rtc_wake_hour", 0), 23, dm_bin);
	const uint8_t min = ms7d98_encode_rtc_field(get_uint_option("rtc_wake_min", 0), 59, dm_bin);
	const uint8_t sec = ms7d98_encode_rtc_field(get_uint_option("rtc_wake_sec", 0), 59, dm_bin);

	cmos_write(sec, RTC_CLK_SECOND_ALARM);
	cmos_write(min, RTC_CLK_MINUTE_ALARM);
	cmos_write(hr, RTC_CLK_HOUR_ALARM);
	cmos_write((cmos_read(RTC_DATE_ALARM) & 0xc0U) | (day & 0x3fU), RTC_DATE_ALARM);

	/* Clear any pending RTC alarm interrupt flag and arm AIE */
	(void)cmos_read(RTC_INTR_FLAGS);
	cmos_write_inner(ctrl | RTC_AIE, RTC_CONTROL);

	/* Clear pending PM1 RTC_STS so an older alarm does not immediately wake S5 */
	outw(RTC_STS, ACPI_BASE_ADDRESS + PM1_STS);
}

void mainboard_smi_sleep_finalize(u8 slp_typ)
{
	if (slp_typ < ACPI_S3)
		return;

	const bool entering_s4_s5 = (slp_typ == ACPI_S4 || slp_typ == ACPI_S5);
	const bool erp_ready = get_uint_option("erp_ready", 0) != 0;
	const bool usb_stby  = get_uint_option("usb_standby_power", 1) != 0;
	const bool wake_lan  = get_uint_option("wake_on_lan", 0) != 0;
	const bool wake_usb  = get_uint_option("wake_on_usb", 0) != 0;
	const bool wake_rtc  = get_uint_option("wake_on_rtc", 0) != 0;

	const struct ms7d98_wake_masks wm =
		ms7d98_calc_wake_masks(erp_ready, wake_lan, wake_usb, wake_rtc, entering_s4_s5);

	program_sio_sleep_state(slp_typ, erp_ready, usb_stby, wake_usb, wake_lan);

	/*
	 * Configure PCH PM1_EN & GPE0_EN(GPE_STD) wake events (OEM 292_WakEvn):
	 * - On S4 hibernate entry, mirror S5's AFTERG3_EN power-failure latch and
	 *   ErP GPE teardown before re-arming allowed wake masks.
	 * - On S3 suspend-to-RAM, preserve OS-armed PME_B0_EN / PCIe wake GPEs
	 *   when wake_on_usb / wake_on_lan are at default (Disabled) so OS
	 *   keyboard/mouse wake from S3 works natively.
	 */
	if (slp_typ == ACPI_S4) {
		const unsigned int ac_mode = get_uint_option(
			"power_on_after_fail", CONFIG_MAINBOARD_POWER_FAILURE_STATE);
		if (ac_mode == MS7D98_AC_LOSS_OFF || ac_mode == MS7D98_AC_LOSS_LAST_STATE)
			pmc_set_power_failure_state(false);
		if (erp_ready)
			pmc_disable_all_gpe();
	}

	u16 pm1_en = pmc_read_pm1_enable();
	uint32_t gpe_en = 0;
	uint32_t gpe_dis = entering_s4_s5 ? (PME_B0_EN | PME_EN | PCI_EXP_EN) : 0;

	if (wm.enable_pcie_wake) {
		pm1_en &= ~PCIEXPWAK_DIS;
		gpe_en |= PME_EN | PCI_EXP_EN;
	} else if (entering_s4_s5) {
		pm1_en |= PCIEXPWAK_DIS;
	}

	if (wm.enable_pme_b0)
		gpe_en |= PME_B0_EN;

	if (gpe_dis & ~gpe_en)
		pmc_disable_std_gpe(gpe_dis & ~gpe_en);
	if (gpe_en) {
		outl(gpe_en, ACPI_BASE_ADDRESS + GPE0_STS(GPE_STD));
		pmc_enable_std_gpe(gpe_en);
	}

	if (wm.disable_rtc_wake) {
		pm1_en &= ~RTC_EN;
	} else if (wm.program_rtc_alarm) {
		program_rtc_wake_alarm();
		pm1_en |= RTC_EN;
	}

	pmc_enable_pm1(pm1_en);
}
