/* SPDX-License-Identifier: GPL-2.0-only */

#include <cf9_reset.h>
#include <pc80/mc146818rtc.h>
#include <types.h>
#include "mem_recovery.h"
#include "peg_speed.h"

/* Upper CMOS bank, not used by anything else on this board */
#define STATE_CMOS_BASE		0xf0
#define STATE_MAGIC		0x5a

struct mem_state {
	uint8_t magic;
	uint8_t pending;
	uint8_t level;
	uint8_t fails;
	uint8_t resets;
	uint8_t trained_level;
	uint16_t hash;		/* settings of the current attempt */
	uint16_t trained_hash;	/* settings of the last successful boot */
	uint8_t rtc_lost;	/* loss already handled, chipset status may be sticky */
	uint8_t checksum;
} __packed;

_Static_assert(STATE_CMOS_BASE + sizeof(struct mem_state) <= 0xfc,
	       "CMOS mem_state overlaps peg_state");

static uint8_t state_checksum(const struct mem_state *st)
{
	const uint8_t *p = (const uint8_t *)st;
	uint8_t sum = 0xa5;

	for (size_t i = 0; i < offsetof(struct mem_state, checksum); i++)
		sum = (uint8_t)((sum << 1) | (sum >> 7)) ^ p[i];

	return sum;
}

static bool state_load(struct mem_state *st)
{
	uint8_t *p = (uint8_t *)st;

	for (size_t i = 0; i < sizeof(*st); i++)
		p[i] = cmos_read(STATE_CMOS_BASE + i);

	if (st->magic == STATE_MAGIC && st->checksum == state_checksum(st) &&
	    st->level <= MEM_LEVEL_LAST_RESORT)
		return true;

	*st = (struct mem_state) { .magic = STATE_MAGIC };
	return false;
}

static void state_store(struct mem_state *st)
{
	const uint8_t *p = (const uint8_t *)st;

	st->checksum = state_checksum(st);
	for (size_t i = 0; i < sizeof(*st); i++) {
		if (cmos_read(STATE_CMOS_BASE + i) != p[i])
			cmos_write(p[i], STATE_CMOS_BASE + i);
	}
}

struct mem_attempt mem_recovery_begin(uint16_t hash, bool custom, bool rtc_lost)
{
	struct mem_state st;
	bool valid = state_load(&st);

	if (rtc_lost && !st.rtc_lost)
		valid = false;
	st.rtc_lost = rtc_lost;

	if (!valid) {
		st.hash = hash;
		st.level = custom ? MEM_LEVEL_SAFE : MEM_LEVEL_USER;
		st.fails = 0;
		st.resets = 0;
	} else if (st.hash != hash) {
		/* New settings or DIMMs always get a fresh chance */
		st.hash = hash;
		st.level = MEM_LEVEL_USER;
		st.fails = 0;
		st.resets = 0;
	} else if (st.pending) {
		st.resets = 0;
		if (st.fails < UINT8_MAX)
			st.fails++;
		if (st.fails >= MEM_MAX_FAILS && st.level < MEM_LEVEL_LAST_RESORT) {
			st.level++;
			st.fails = 0;
		}
	}

	st.pending = 1;
	state_store(&st);

	return (struct mem_attempt) {
		.level = st.level,
		.retrain = !valid || st.fails || st.trained_hash != st.hash ||
			   st.trained_level != st.level,
	};
}

enum mem_level mem_recovery_level(void)
{
	struct mem_state st;

	state_load(&st);
	return st.level;
}

void mem_recovery_planned_reset(void)
{
	struct mem_state st;

	if (!state_load(&st) || !st.pending)
		return;

	/* Don't let settings which make FSP reset forever escape recovery */
	if (st.resets >= MEM_MAX_RESETS)
		return;

	st.resets++;
	st.pending = 0;
	state_store(&st);
}

void mem_recovery_success(void)
{
	struct mem_state st;

	/* Nothing pending: S3 resume or recovery is disabled */
	if (!state_load(&st) || !st.pending)
		return;

	st.pending = 0;
	st.fails = 0;
	st.resets = 0;
	st.trained_hash = st.hash;
	st.trained_level = st.level;
	state_store(&st);
}

bool mem_recovery_clear(uint16_t hash)
{
	struct mem_state st;
	const bool valid = state_load(&st);
	const bool retrain = !valid || st.trained_hash != hash ||
			     st.trained_level != MEM_LEVEL_USER;

	/* Keep it valid and track hash so config changes retrain even with recovery off */
	st = (struct mem_state) {
		.magic = STATE_MAGIC,
		.hash = hash,
		.trained_hash = hash,
		.rtc_lost = st.rtc_lost,
	};
	state_store(&st);
	return retrain;
}

void mem_recovery_forgive(void)
{
	struct mem_state st;

	if (!state_load(&st) || !st.pending)
		return;

	st.pending = 0;
	state_store(&st);
}

void cf9_reset_prepare(void)
{
	if (ENV_RAMINIT || ENV_RAMSTAGE) {
		mem_recovery_planned_reset();
		peg_gen5_planned_reset();
	}
}
