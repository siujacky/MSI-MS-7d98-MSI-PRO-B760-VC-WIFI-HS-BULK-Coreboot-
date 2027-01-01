/* SPDX-License-Identifier: GPL-2.0-only */

#ifndef MAINBOARD_MSI_MS7D98_MEM_RECOVERY_H
#define MAINBOARD_MSI_MS7D98_MEM_RECOVERY_H

#include <types.h>

/*
 * Memory training failure recovery.
 *
 * Every cold boot marks the attempt as pending in CMOS before calling FSP-M,
 * the mark is removed right before the payload starts. If the mark is still
 * there on the next boot, the previous attempt died. Resets requested by
 * firmware while an attempt is pending are not failures.
 *
 * After MEM_MAX_FAILS failures the next safer level is used. The level sticks
 * until the memory settings or the installed DIMMs change.
 *
 * Settings are stored in flash. To have a way out if bad settings only fail
 * after the payload started, custom settings are also not used after CMOS was
 * cleared or lost power, until they're changed.
 */
enum mem_level {
	MEM_LEVEL_USER = 0,	/* settings from the setup menu */
	MEM_LEVEL_SAFE,		/* JEDEC, 3600 MT/s, conservative training */
	MEM_LEVEL_LAST_RESORT,	/* JEDEC, 3200 MT/s, Gear 2 */
};

#define MEM_MAX_FAILS	2
/* More back-to-back firmware resets than this count as a failure */
#define MEM_MAX_RESETS	8

struct mem_attempt {
	enum mem_level level;
	bool retrain;		/* last successful training used other settings */
};

struct mem_attempt mem_recovery_begin(uint16_t hash, bool custom, bool rtc_lost);
enum mem_level mem_recovery_level(void);
void mem_recovery_planned_reset(void);
void mem_recovery_success(void);
void mem_recovery_forgive(void);
bool mem_recovery_clear(uint16_t hash);

#endif /* MAINBOARD_MSI_MS7D98_MEM_RECOVERY_H */
