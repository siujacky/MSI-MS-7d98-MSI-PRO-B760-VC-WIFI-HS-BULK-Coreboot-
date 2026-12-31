/* SPDX-License-Identifier: GPL-2.0-only */

#include <pc80/mc146818rtc.h>
#include <types.h>
#include "peg_speed.h"

/* Upper CMOS bank, right behind the memory recovery state */
#define STATE_CMOS_BASE		0xfc
#define STATE_MAGIC		0xc5

#define FLAG_PENDING		BIT(0)
#define FLAG_FALLBACK		BIT(1)
#define FLAG_LINK		BIT(2)	/* reason for the fallback */

struct peg_state {
	uint8_t magic;
	uint8_t flags;
	uint8_t fails : 4;
	uint8_t resets : 4;
	uint8_t checksum;
} __packed;

_Static_assert(STATE_CMOS_BASE + sizeof(struct peg_state) <= 0x100, "CMOS state too big");

static uint8_t state_checksum(const struct peg_state *st)
{
	const uint8_t *p = (const uint8_t *)st;
	uint8_t sum = 0x3c;

	for (size_t i = 0; i < offsetof(struct peg_state, checksum); i++)
		sum = (uint8_t)((sum << 1) | (sum >> 7)) ^ p[i];

	return sum;
}

static bool state_load(struct peg_state *st)
{
	uint8_t *p = (uint8_t *)st;

	for (size_t i = 0; i < sizeof(*st); i++)
		p[i] = cmos_read(STATE_CMOS_BASE + i);

	if (st->magic == STATE_MAGIC && st->checksum == state_checksum(st))
		return true;

	*st = (struct peg_state) { .magic = STATE_MAGIC };
	return false;
}

static void state_store(struct peg_state *st)
{
	const uint8_t *p = (const uint8_t *)st;

	st->checksum = state_checksum(st);
	for (size_t i = 0; i < sizeof(*st); i++) {
		if (cmos_read(STATE_CMOS_BASE + i) != p[i])
			cmos_write(p[i], STATE_CMOS_BASE + i);
	}
}

bool peg_gen5_begin(bool enabled, bool s3wake, bool *failed)
{
	struct peg_state st;

	*failed = false;
	state_load(&st);

	/* Resume has to use what the cold boot used */
	if (s3wake)
		return enabled && !(st.flags & FLAG_FALLBACK);

	if (!enabled) {
		/* Turning the option off and on again gives Gen5 a fresh chance */
		st = (struct peg_state) { .magic = STATE_MAGIC };
		state_store(&st);
		return false;
	}

	if (st.flags & FLAG_FALLBACK)
		return false;

	if (st.flags & FLAG_PENDING) {
		*failed = true;
		st.resets = 0;
		st.fails++;
		if (st.fails >= PEG_MAX_FAILS) {
			st.flags = FLAG_FALLBACK;
			st.fails = 0;
			state_store(&st);
			return false;
		}
	}

	st.flags |= FLAG_PENDING;
	state_store(&st);
	return true;
}

bool peg_gen5_pending(void)
{
	struct peg_state st;

	return state_load(&st) && (st.flags & FLAG_PENDING);
}

void peg_gen5_link_failed(void)
{
	struct peg_state st;

	state_load(&st);
	st.flags = FLAG_FALLBACK | FLAG_LINK;
	st.fails = 0;
	st.resets = 0;
	state_store(&st);
}

void peg_gen5_planned_reset(void)
{
	struct peg_state st;

	if (!state_load(&st) || !(st.flags & FLAG_PENDING))
		return;

	/* Don't let an endless reset loop escape the fallback */
	if (st.resets >= PEG_MAX_RESETS)
		return;

	st.resets++;
	st.flags &= ~FLAG_PENDING;
	state_store(&st);
}

void peg_gen5_success(void)
{
	struct peg_state st;

	if (!state_load(&st) || !(st.flags & FLAG_PENDING))
		return;

	st.flags &= ~FLAG_PENDING;
	st.fails = 0;
	st.resets = 0;
	state_store(&st);
}

enum peg_status peg_gen5_status(void)
{
	struct peg_state st;

	if (!state_load(&st) || !(st.flags & FLAG_FALLBACK))
		return PEG_STATUS_NORMAL;

	return (st.flags & FLAG_LINK) ? PEG_STATUS_FALLBACK_LINK : PEG_STATUS_FALLBACK_BOOT;
}
