MCU_SUB_VARIANT = nrf52840
SD_VERSION = 7.3.0
CFLAGS += -DDEVICE_NAME='"T1KE_DFU"'
CFLAGS += -DGDFU_BOARD_ID=10

# LR1110 radio, 868 and 915 MHz only.
GDFU_RADIO_HAL = gdfu_radio_hal_lr1110
CFLAGS += -DGDFU_RADIO_LR1110=1
CFLAGS += -DGDFU_PROFILE_MIN=2
GDFU_PROFILE ?= 2

# GFSK radio: GFSK_DFU_REPEATER=1 (receiver, profile compiled in) or GFSK_DFU_COMPANION=1 (sender, profile chosen at runtime).
ifeq ($(GFSK_DFU_REPEATER),1)
CFLAGS += -DGFSK_DFU_REPEATER=1
endif

ifeq ($(GFSK_DFU_COMPANION),1)
CFLAGS += -DGFSK_DFU_COMPANION=1
endif

# Ships a Companion Bootloader image (t1000_e_companion-<version>) in CI releases.
GDFU_PROXY_BOARD = 1
