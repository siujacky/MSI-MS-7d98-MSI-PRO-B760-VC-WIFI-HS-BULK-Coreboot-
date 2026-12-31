/* SPDX-License-Identifier: GPL-2.0-only */

#include <arch/io.h>
#include <bootblock_common.h>
#include <device/pnp_ops.h>
#include <gpio.h>
#include <option.h>
#include <superio/nuvoton/common/nuvoton.h>
#include <superio/nuvoton/nct6687d/nct6687d.h>
#include <superio/nuvoton/nct6687d/nct6687d_ec.h>
#include "gpio.h"
#include "oem_features.h"

#define CIR_DEV PNP_DEV(0x4e, NCT6687D_CIR)
#define GPIO_DEV PNP_DEV(0x4e, NCT6687D_GPIO_0_7)
#define SERIAL_DEV PNP_DEV(0x4e, NCT6687D_SP1)
#define ACPI_DEV PNP_DEV(0x4e, NCT6687D_ACPI)
#define POWER_DEV PNP_DEV(0x4e, NCT6687D_SLEEP_PWR)
#define TACH_DEV PNP_DEV(0x4e, NCT6687D_TACH_PWM)
#define P80_UART_DEV PNP_DEV(0x4e, NCT6687D_P80_UART)
#define EC_DEV PNP_DEV(0x4e, NCT6687D_EC)
#define EC_IO_BASE 0xa20

static __attribute__((noinline)) void configure_jcom1_serial_mode(void)
{
	const unsigned int mode = get_uint_option("edk2_serial_console", 0);
	const uint8_t scr = (mode == 1) ? 0x51 : ((mode == 2) ? 0x52 : 0x50);

	outb(scr, CONFIG_TTYS0_BASE + 7);
}

static void configure_front_panel_power_led(void)
{
	const struct ms7d98_power_led_regs led =
		ms7d98_calc_power_led_regs(get_uint_option("power_led_mode", 0), false);

	pnp_write_config(POWER_DEV, 0xe7, led.ldn_d_e7);
	pnp_write_config(POWER_DEV, 0xe8, led.ldn_d_e8);
}

void bootblock_mainboard_early_init(void)
{
	const unsigned int ac_mode = get_uint_option("power_on_after_fail",
						     CONFIG_MAINBOARD_POWER_FAILURE_STATE);
	const bool erp_ready = get_uint_option("erp_ready", 0) != 0;
	const bool usb_stby = get_uint_option("usb_standby_power", 1) != 0;
	const bool wake_usb = get_uint_option("wake_on_usb", 0) != 0;
	const bool wake_lan = get_uint_option("wake_on_lan", 0) != 0;

	/* Turn CPU_LED off and DRAM_LED on while entering romstage DRAM training. */
	gpio_configure_pads(early_gpio_table, ARRAY_SIZE(early_gpio_table));
	if (!get_uint_option("ez_debug_leds", 1))
		gpio_output(GPP_H22, 1);

	/* Mirror MSI PRO B760-VC WIFI (DDR5) NCT6687D-W Global Configuration */
	nuvoton_pnp_enter_conf_state(GPIO_DEV);
	pnp_write_config(GPIO_DEV, 0x13, 0xff);
	pnp_write_config(GPIO_DEV, 0x14, 0xff);
	pnp_write_config(GPIO_DEV, 0x15, 0xaa);
	pnp_write_config(GPIO_DEV, 0x1a, 0x02);
	pnp_write_config(GPIO_DEV, 0x1b, 0x02);
	pnp_write_config(GPIO_DEV, 0x1e, 0xaa);
	pnp_write_config(GPIO_DEV, 0x1f, 0xb2);
	pnp_write_config(GPIO_DEV, 0x22, 0xbd);
	pnp_write_config(GPIO_DEV, 0x23, 0xdf);
	pnp_write_config(GPIO_DEV, 0x24, 0x39);
	pnp_write_config(GPIO_DEV, 0x25, 0xfe);
	pnp_write_config(GPIO_DEV, 0x26, 0x40);
	pnp_write_config(GPIO_DEV, 0x27, 0xb7);
	pnp_write_config(GPIO_DEV, 0x29, 0xfb);
	pnp_write_config(GPIO_DEV, 0x2a, 0x80);
	pnp_write_config(GPIO_DEV, 0x2b, 0x20);
	pnp_write_config(GPIO_DEV, 0x2c, 0x80);
	pnp_write_config(GPIO_DEV, 0x2d, 0x82);
	pnp_write_config(GPIO_DEV, 0x2f, 0x82);	/* Live DDR5 superiotool value (0x82) */

	/* LDN 0x06 (CIR): mask unused CIR pins matching live DDR5 superiotool dump */
	pnp_set_logical_device(CIR_DEV);
	pnp_write_config(CIR_DEV, 0xf0, 0xff);
	pnp_write_config(CIR_DEV, 0xf1, 0xff);
	pnp_write_config(CIR_DEV, 0xf2, 0xff);
	pnp_write_config(CIR_DEV, 0xf3, 0xff);

	/* LDN 0x07 (GPIO0-7): select LDN 0x07 & bank 0xf0=0x00 first (stock NCT6687DPeiInit) */
	pnp_set_logical_device(GPIO_DEV);
	pnp_unset_and_set_config(GPIO_DEV, 0x30, 0x08, 0x00);
	pnp_write_config(GPIO_DEV, 0xf0, 0x00);
	pnp_write_config(GPIO_DEV, 0xe0, 0x40);
	pnp_write_config(GPIO_DEV, 0xe1, 0x40);
	pnp_write_config(GPIO_DEV, 0xe2, 0x1f);
	pnp_unset_and_set_config(GPIO_DEV, 0xe3, 0x40, 0x00);

	/* LDN 0x0a (ACPI) & LDN 0x0d (Deep Sleep, Power Fault, Power LED, ErP, AC Loss) */
	pnp_set_logical_device(ACPI_DEV);
	pnp_set_enable(ACPI_DEV, 1);
	pnp_write_config(ACPI_DEV, 0x70, 0x40);
	pnp_write_config(ACPI_DEV, 0xe7, 0x0d);
	pnp_write_config(ACPI_DEV, 0xe8, 0xc0);
	pnp_write_config(ACPI_DEV, 0xfc, 0x00);
	const uint8_t cur_eb = pnp_read_config(ACPI_DEV, 0xeb);
	const uint8_t cur_ec = pnp_read_config(ACPI_DEV, 0xec);

	pnp_set_logical_device(POWER_DEV);
	const uint8_t cur_d30 = pnp_read_config(POWER_DEV, 0x30);
	const uint8_t cur_df0 = pnp_read_config(POWER_DEV, 0xf0);

	const struct ms7d98_ac_loss_regs ac =
		ms7d98_calc_ac_loss_regs(ac_mode, false, cur_eb, 0x0d, cur_ec, cur_df0);
	const struct ms7d98_standby_regs stby =
		ms7d98_calc_standby_regs(erp_ready, usb_stby, wake_usb, wake_lan,
					 false, cur_d30, 0x00);

	pnp_set_logical_device(ACPI_DEV);
	pnp_write_config(ACPI_DEV, 0xeb, ac.ldn_a_eb);
	pnp_write_config(ACPI_DEV, 0xe7, ac.ldn_a_e7);
	pnp_write_config(ACPI_DEV, 0xec, ac.ldn_a_ec);

	pnp_set_logical_device(POWER_DEV);
	pnp_write_config(POWER_DEV, 0x30, stby.ldn_d_30);
	pnp_write_config(POWER_DEV, 0xe2, 0x07);
	pnp_write_config(POWER_DEV, 0xe3, 0x03);
	configure_front_panel_power_led();
	pnp_write_config(POWER_DEV, 0xf3, 0x80);
	pnp_write_config(POWER_DEV, 0xf0, ac.ldn_d_f0);

	/* LDN 0x0e (TACHIN/PWMOUT Assignment): live DDR5 fan header mux (0x43, 0x05) */
	pnp_set_logical_device(TACH_DEV);
	pnp_write_config(TACH_DEV, 0xe0, 0x43);
	pnp_write_config(TACH_DEV, 0xe1, 0x05);

	/* LDN 0x08 (PORT80 UART): live DDR5 value (0xe4 = 0x00, 0xe5 = 0x0f) */
	pnp_set_logical_device(P80_UART_DEV);
	pnp_write_config(P80_UART_DEV, 0xe4, 0x00);
	pnp_write_config(P80_UART_DEV, 0xe5, 0x0f);

	/* LDN 0x0b (EC Hardware Monitor) */
	pnp_set_logical_device(EC_DEV);
	pnp_set_iobase(EC_DEV, PNP_IDX_IO0, EC_IO_BASE);
	pnp_set_enable(EC_DEV, 1);

	nct6687d_ec_and_or_page_ff(EC_IO_BASE, 6, 0x61, 0x3f, 0xc0);
	nct6687d_ec_and_or_page(EC_IO_BASE, 0, 0x34, 0xc0, 0x00);
	nct6687d_ec_and_or_page_ff(EC_IO_BASE, 8, 0x07, 0xff, 0x03);
	nct6687d_ec_and_or_page_ff(EC_IO_BASE, 8, 0x01, 0xdf, 0x00); /* 33_MsiSmartBootPei */
	nct6687d_ec_and_or_page_ff(EC_IO_BASE, 0x0f, 0x44, 0x00, 0x00); /* 39_ProjectConfig_PEI */
	nct6687d_ec_and_or_page(EC_IO_BASE, 0, 0x3d, 0x3f, stby.ec_p0_3d);
	nct6687d_ec_and_or_page_ff(EC_IO_BASE, 8, 0x00, 0xff, 0x00);
	nct6687d_ec_and_or_page_ff(EC_IO_BASE, 0, 0x34, 0xfb, 0x00);

	nuvoton_pnp_exit_conf_state(EC_DEV);
	nuvoton_enable_serial(SERIAL_DEV, CONFIG_TTYS0_BASE);
	configure_jcom1_serial_mode();
}
