## SPDX-License-Identifier: GPL-2.0-only

bootblock-y += bootblock.c
romstage-y += romstage_fsp_params.c mem_options.c peg_speed.c
ramstage-y += ramstage.c peg_speed.c
smm-y += smihandler.c mem_recovery.c
all-y += mem_recovery.c die.c

ramstage-$(CONFIG_DRIVERS_OPTION_CFR) += cfr.c hwmon_explorer.c

ifeq ($(CONFIG_MS7D98_INCLUDE_RTK_UNDI),y)
cbfs-files-y += efi/RtkUndiDxe.efi
efi/RtkUndiDxe.efi-file := $(call strip_quotes,$(CONFIG_MS7D98_RTK_UNDI_FILE))
efi/RtkUndiDxe.efi-type := raw
efi/RtkUndiDxe.efi-compression := LZMA
endif
