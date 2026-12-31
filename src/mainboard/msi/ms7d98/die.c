/* SPDX-License-Identifier: GPL-2.0-only */

#include <console/console.h>
#include <delay.h>
#include <gpio.h>
#include <pc80/i8254.h>

static gpio_t fatal_ez_led_pad(void)
{
	if (ENV_BOOTBLOCK)
		return GPP_H21; /* CPU_LED# */
	if (ENV_SEPARATE_ROMSTAGE)
		return GPP_H22; /* DRAM_LED# */
	return GPP_H20;         /* BOOT_LED# */
}

static void beep_and_blink(gpio_t ez_pad)
{
	static uint8_t blink = 0;
	static uint8_t beep_count = 0;

	/* Blink front-panel SATA LED (GPP_E8) and stage EZ Debug LED (active low) */
	gpio_set(GPP_E8, blink);
	gpio_set(ez_pad, !blink);

	/* Limit audible alarm to 12 beeps on JFP2 speaker */
	if (beep_count < 12) {
		beep(800, 300);
		mdelay(200);
		beep_count++;
	} else {
		mdelay(500);
	}

	blink ^= 1;
}

void die_notify(void)
{
	if (ENV_POSTCAR)
		return;

	const gpio_t ez_pad = fatal_ez_led_pad();
	gpio_output(GPP_E8, 0);
	gpio_output(ez_pad, 0);

	while (1) {
		beep_and_blink(ez_pad);
		beep_and_blink(ez_pad);
		beep_and_blink(ez_pad);
		beep_and_blink(ez_pad);
		delay(2);
	}
}
