/* SPDX-License-Identifier: GPL-2.0-only */

#ifndef MAINBOARD_MSI_MS7D98_PEG_SPEED_H
#define MAINBOARD_MSI_MS7D98_PEG_SPEED_H

#include <types.h>

/*
 * Optional PCIe Gen5 on PCI_E1 with fallback to Gen4.
 *
 * The slot is a PCIe 4.0 slot according to the vendor, the CPU port behind
 * it is Gen5 capable. Running it at Gen5 is out of spec for the board, so an
 * attempt is tracked in CMOS the same way memory training is:
 *
 * - a boot which doesn't reach the payload PEG_MAX_FAILS times in a row,
 * - no link at all, or
 * - a link which came up slower or narrower than both ends support
 *
 * make the port go back to Gen4 until the option is turned off and on again.
 */
enum peg_status {
	PEG_STATUS_NORMAL = 0,		/* no fallback active */
	PEG_STATUS_FALLBACK_BOOT,	/* boots with Gen5 didn't finish */
	PEG_STATUS_FALLBACK_LINK,	/* link was down or degraded at Gen5 */
};

#define PEG_MAX_FAILS	2
#define PEG_MAX_RESETS	8

bool peg_gen5_begin(bool enabled, bool s3wake, bool *failed);
bool peg_gen5_pending(void);
void peg_gen5_link_failed(void);
void peg_gen5_planned_reset(void);
void peg_gen5_success(void);
enum peg_status peg_gen5_status(void);

#endif /* MAINBOARD_MSI_MS7D98_PEG_SPEED_H */
