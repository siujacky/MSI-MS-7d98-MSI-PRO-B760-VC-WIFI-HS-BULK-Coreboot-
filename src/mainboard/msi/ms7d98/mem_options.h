/* SPDX-License-Identifier: GPL-2.0-only */

#ifndef MAINBOARD_MSI_MS7D98_MEM_OPTIONS_H
#define MAINBOARD_MSI_MS7D98_MEM_OPTIONS_H

#include <fsp/api.h>

/* Apply the setup menu's memory options and failure recovery to the FSP-M UPDs */
void mem_options_apply(FSPM_UPD *mupd);

#endif /* MAINBOARD_MSI_MS7D98_MEM_OPTIONS_H */
