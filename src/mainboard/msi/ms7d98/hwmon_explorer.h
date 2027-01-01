/* SPDX-License-Identifier: GPL-2.0-only */

#ifndef MSI_MS7D98_HWMON_EXPLORER_H
#define MSI_MS7D98_HWMON_EXPLORER_H

#include <drivers/option/cfr_frontend.h>
#include <types.h>

uint16_t ms7d98_get_smbus_io_base(void);

/* Live Hardware Monitor callbacks (NCT6687D-W EC @ 0xa20 + CPU MSRs + DDR5 SPD5118) */
void ms7d98_hwmon_cpu_temp_cb(struct sm_object *new);
void ms7d98_hwmon_board_temps_cb(struct sm_object *new);
void ms7d98_hwmon_ddr5_temps_cb(struct sm_object *new);
void ms7d98_hwmon_volt_core_cb(struct sm_object *new);
void ms7d98_hwmon_volt_psu_cb(struct sm_object *new);
void ms7d98_hwmon_fan_cpu_pump_cb(struct sm_object *new);
void ms7d98_hwmon_fan_sys1_3_cb(struct sm_object *new);
void ms7d98_hwmon_fan_sys4_5_cb(struct sm_object *new);

/* Live Board Explorer & Memory-Z callbacks */
void ms7d98_explorer_cpu_cb(struct sm_object *new);
void ms7d98_explorer_power_cb(struct sm_object *new);
void ms7d98_explorer_mem_summary_cb(struct sm_object *new);
void ms7d98_explorer_dimm_a1_cb(struct sm_object *new);
void ms7d98_explorer_dimm_a2_cb(struct sm_object *new);
void ms7d98_explorer_dimm_b1_cb(struct sm_object *new);
void ms7d98_explorer_dimm_b2_cb(struct sm_object *new);
void ms7d98_explorer_dram_rgb_cb(struct sm_object *new);
void ms7d98_explorer_pcie1_cb(struct sm_object *new);
void ms7d98_explorer_m2_nvme_cb(struct sm_object *new);
void ms7d98_explorer_pch_slots_cb(struct sm_object *new);
void ms7d98_explorer_onboard_cb(struct sm_object *new);
void ms7d98_explorer_sata_cb(struct sm_object *new);

#endif /* MSI_MS7D98_HWMON_EXPLORER_H */
