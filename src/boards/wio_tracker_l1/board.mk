MCU_SUB_VARIANT = nrf52840
SD_VERSION = 7.3.0
CFLAGS += -DDEVICE_NAME='"WTL1_DFU"'
CFLAGS += -DGDFU_BOARD_ID=8

# GFSK radio: Companion Bootloader only (GFSK_DFU_COMPANION=1, profile chosen at runtime); no repeater build.
ifeq ($(GFSK_DFU_COMPANION),1)
CFLAGS += -DGFSK_DFU_COMPANION=1
endif
# Ships a Companion Bootloader image (wio_tracker_l1_companion-<version>) in CI releases.
GDFU_PROXY_BOARD = 1
